// The clipboard without needing the focus (ext-data-control): what we offer, and what others copy.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sendfile.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "shell.h"
#include "protocols/ext-data-control-v1.h"

// Wayland 1.23 has this. Without it the first selection a device tells of counts as the old one.
extern struct wl_display *wl_proxy_get_display(struct wl_proxy *) __attribute__((weak));

enum { MOST = 1 << 20, STEP = 64 << 10, FORMATS = 8 << 10, KNOWN_ROOM = 512, SERVE_MS = 10, STALL_MS = 2000 };
enum { QUIET_MS = 2000, READ_MS = 30000 };  // how long an owner may be silent, and a read may take in all
// Marks what we offer, so that we never read back and store our own copies.
#define OWN "application/x-caedes-own"
#define HINT "x-kde-passwordManagerHint"

// The formats that `choose` in pkg/caedes_clip/kinds.blood knows. The first ones mean plain text.
enum { TEXTS = 5 };
static const char *const KNOWN[] = {
  "text/plain;charset=utf-8", "text/plain", "UTF8_STRING", "STRING", "TEXT", "text/uri-list", "x-special/gnome-copied-files",
  "image/gif", "image/png", "image/jpeg", "image/jpg", "image/webp", "image/avif", "image/bmp", "image/tiff", "image/svg+xml", "text/html",
};
// Its place in KNOWN, or -1.
static int known(const char *mime) {
  int i = sizeof KNOWN / sizeof *KNOWN;
  while (--i >= 0 && strcmp(mime, KNOWN[i])) {}
  return i;
}

static struct ext_data_control_manager_v1 *manager;
static struct ext_data_control_device_v1 *device;

// ---- what we offer

static struct ext_data_control_source_v1 *source;
static char *text;  // at most MOST bytes, kept until another program copies something
static size_t text_len;
static int file = -1;  // or this file's content, of which we hold only the descriptor
static off_t file_len;
static bool plain;  // it is plain text

static void withdraw(void) {
  if (source) ext_data_control_source_v1_destroy(source);
  source = NULL;
  free(text);
  text = NULL;
  text_len = 0;
  if (file >= 0) close(file);
  file = -1;
}
// The history empties the file of a large text that the user deletes. Then it is not on offer any more.
static bool deleted(void) {
  struct stat st;
  if (file < 0 || (!fstat(file, &st) && st.st_size >= file_len)) return false;
  withdraw();
  return true;
}

// Write from `*at` on. A reader that takes nothing for `stall` ms, or a transfer longer than `all` ms
// (0: no limit), ends it. False if it only takes longer.
static bool feed(int fd, int from, off_t *at, int stall, int all) {
  uint64_t end = cae_mono_ns() + (uint64_t)all * 1000000u;
  for (;;) {
    ssize_t w = from >= 0 ? sendfile(fd, from, at, MOST) : (size_t)*at < text_len ? write(fd, text + *at, text_len - (size_t)*at) : 0;
    if (!w || (w < 0 && errno != EAGAIN && errno != EINTR)) return true;
    if (w > 0 && from < 0) *at += w;
    uint64_t now = cae_mono_ns();
    if (all && now >= end) return false;
    if (w > 0 || errno == EINTR) continue;
    struct pollfd p = {.fd = fd, .events = POLLOUT};
    int ready = poll(&p, 1, all ? (int)((end - now) / 1000000u) + 1 : stall);
    if (!ready) return !all;
    if (ready > 0 && p.revents & POLLERR) return true;
  }
}

// A program that reads slowly is served by a child of its own, so that it holds up neither us nor
// the next reader. The child is a grandchild: nobody has to wait for it.
static void serve_apart(int fd, off_t at) {
  pid_t p = fork();
  if (p < 0) return;
  if (p) {
    while (waitpid(p, NULL, 0) < 0 && errno == EINTR) {}
    return;
  }
  if (fork()) _exit(0);
  // Our sockets and locks must not outlive us in here.
  int to = fcntl(fd, F_DUPFD, 64), from = file >= 0 ? fcntl(file, F_DUPFD, 64) : -1;
  if (dup2(to, 3) < 0 || (file >= 0 && dup2(from, 4) < 0)) _exit(1);
  close_range(from < 0 ? 4 : 5, ~0u, 0);
  signal(SIGPIPE, SIG_IGN);
  alarm(120);
  feed(3, from < 0 ? -1 : 4, &at, STALL_MS, 0);
  _exit(0);
}

static void src_send(void *d, struct ext_data_control_source_v1 *s, const char *mime, int32_t fd) {
  (void)d;
  if (s == source && strcmp(mime, OWN) && !deleted()) {
    fcntl(fd, F_SETFL, O_NONBLOCK);
    // A reader that closes early must not end us. The signal is held back here only, since programs
    // we start would inherit a changed setting.
    sigset_t pipe_only, before, waiting;
    sigemptyset(&pipe_only);
    sigaddset(&pipe_only, SIGPIPE);
    sigpending(&waiting);
    pthread_sigmask(SIG_BLOCK, &pipe_only, &before);
    off_t at = 0;
    bool done = feed(fd, file, &at, 0, SERVE_MS);
    if (!sigismember(&waiting, SIGPIPE))
      while (sigtimedwait(&pipe_only, NULL, &(struct timespec){0}) < 0 && errno == EINTR) {}
    pthread_sigmask(SIG_SETMASK, &before, NULL);
    if (!done) serve_apart(fd, at);
  }
  close(fd);
}
static void src_cancelled(void *d, struct ext_data_control_source_v1 *s) {
  (void)d;
  if (s == source) withdraw();
  else ext_data_control_source_v1_destroy(s);
}
static const struct ext_data_control_source_v1_listener src_l = {src_send, src_cancelled};

// ---- reading what another program copied

static struct {
  int pipe, out;
  size_t got, most;
  uint64_t quiet_at, end_at;
  char path[4096];
} job = {.pipe = -1, .out = -1};
// `outcome` in clip.blood reads these numbers.
enum { NOTHING, DONE, SILENT, SLOW, LARGE, NEWER, DISK, FAILED };
static int ended;

static void stop(int why) {
  if (job.pipe < 0) return;
  close(job.pipe);
  if (close(job.out) && why == DONE) why = DISK;
  job.pipe = job.out = -1;
  if (why != DONE) unlink(job.path);
  ended = why;
}
// Move on with the running read, at most 1 MB at a time.
static void pump(void) {
  uint64_t now = cae_mono_ns();
  for (int i = 0; i < 16 && job.pipe >= 0; i++) {
    size_t room = job.most - job.got;
    ssize_t n = splice(job.pipe, NULL, job.out, NULL, room < STEP ? room + 1 : STEP, SPLICE_F_NONBLOCK | SPLICE_F_MOVE);
    if (n < 0 && errno == EAGAIN) break;
    if (n < 0 && errno != EINTR) stop(DISK);
    if (n == 0) stop(DONE);
    if (n <= 0) continue;
    job.got += (size_t)n;
    job.quiet_at = now + QUIET_MS * 1000000ull;
    if (job.got > job.most) stop(LARGE);
  }
  if (now >= job.end_at) stop(SLOW);
  if (now >= job.quiet_at) stop(SILENT);
}

// ---- hearing of it

// The formats of one offer, each ended by a newline. The last KNOWN_ROOM bytes are for KNOWN only.
struct names { size_t len; uint32_t known; bool hidden; char s[FORMATS + KNOWN_ROOM]; };
static struct names heard, latest;                     // of the offer now being described, and of the newest selection
static struct ext_data_control_offer_v1 *heard_of, *current;  // the newest selection, kept so that it can be read
static bool watching, fresh, settled;                  // settled: what was there before we looked has been told
static struct wl_callback *settling;

static void drop_current(void) {
  if (current) ext_data_control_offer_v1_destroy(current);
  current = NULL;
  fresh = false;
}

static void offer_name(void *d, struct ext_data_control_offer_v1 *o, const char *mime) {
  (void)d;
  if (o != heard_of) return;
  // Seen whatever the length of the list: the name alone is enough to keep our hands off.
  if (!strcmp(mime, HINT) || !strcmp(mime, OWN)) heard.hidden = true;
  int place = known(mime);
  uint32_t bit = place < 0 ? 0 : 1u << place;
  if (bit & heard.known) return;  // told once, however often the owner says it
  heard.known |= bit;
  size_t n = strlen(mime);
  if (!n || n > 255 || strchr(mime, '\n') || heard.len + n + 1 > (bit ? sizeof heard.s : FORMATS)) return;
  memcpy(heard.s + heard.len, mime, n);
  heard.len += n;
  heard.s[heard.len++] = '\n';
}
static const struct ext_data_control_offer_v1_listener offer_l = {offer_name};
static void dev_offer(void *d, struct ext_data_control_device_v1 *v, struct ext_data_control_offer_v1 *o) {
  (void)d; (void)v;
  heard_of = o;
  heard.len = heard.known = heard.hidden = 0;
  ext_data_control_offer_v1_add_listener(o, &offer_l, NULL);
}
static void dev_selection(void *d, struct ext_data_control_device_v1 *v, struct ext_data_control_offer_v1 *o) {
  (void)d; (void)v;
  // What the last owner has sent already is worth having. One that is only leaving has often sent all.
  if (job.pipe >= 0) pump();
  if (o) stop(NEWER);
  drop_current();
  bool new = watching && settled && o == heard_of && !heard.hidden && heard.len;
  if (!settling) settled = true;
  if (!o) return;
  if (o == heard_of) heard_of = NULL;
  if (!new) {
    ext_data_control_offer_v1_destroy(o);
    return;
  }
  current = o;
  fresh = true;
  latest = heard;
}
// Text that is only selected comes this way too. It is never read.
static void dev_primary(void *d, struct ext_data_control_device_v1 *v, struct ext_data_control_offer_v1 *o) {
  (void)d; (void)v;
  if (o == heard_of) heard_of = NULL;
  if (o) ext_data_control_offer_v1_destroy(o);
}
static void drop_device(void) {
  stop(FAILED);
  drop_current();
  if (settling) wl_callback_destroy(settling);
  if (heard_of) ext_data_control_offer_v1_destroy(heard_of);
  if (device) ext_data_control_device_v1_destroy(device);
  settling = NULL;
  heard_of = NULL;
  device = NULL;
  settled = false;
}
static void dev_finished(void *d, struct ext_data_control_device_v1 *v) {
  (void)d;
  if (v == device) drop_device();
}
static const struct ext_data_control_device_v1_listener dev_l = {dev_offer, dev_selection, dev_finished, dev_primary};

static void settle_done(void *d, struct wl_callback *c, uint32_t t) {
  (void)d; (void)t;
  wl_callback_destroy(c);
  settling = NULL;
  settled = true;
}
static const struct wl_callback_listener settle_l = {settle_done};

// 0 there is a device, 1 no display, 2 not offered by the desktop. It is there only from the first use on:
// every change of any clipboard wakes its owner.
static int32_t need_device(void) {
  if (cae_wl_connect()) return 1;
  if (!manager) return 2;
  if (device) return 0;
  device = ext_data_control_manager_v1_get_data_device(manager, cae_wl_seat());
  ext_data_control_device_v1_add_listener(device, &dev_l, NULL);
  // KWin tells first what is on the clipboard already. That is not a new copy, and may be one made
  // while the user had us paused.
  settled = false;
  if (wl_proxy_get_display) {
    settling = wl_display_sync(cae_wl_display());
    wl_callback_add_listener(settling, &settle_l, NULL);
  }
  return 0;
}

// ---- calls from clip.blood

int32_t cae_clip_watch(int32_t on) {
  if (on) {
    int32_t rc = need_device();
    if (!rc) watching = true;
    return rc;
  }
  watching = false;
  stop(NEWER);
  drop_current();
  if (!source) drop_device();  // nothing wakes us any more
  return 0;
}

// The formats of a selection not yet told, one per line. Returns their length, or 0. One longer than
// `cap` is not written, and told again.
size_t cae_clip_offered(uint8_t *out, size_t cap) {
  if (!fresh || latest.len > cap) return fresh ? latest.len : 0;
  fresh = false;
  memcpy(out, latest.s, latest.len);
  return latest.len;
}

// Read the newest selection in this format into a new file. 0 begun, 1 it is gone, 2 no file, 3 out of descriptors.
int32_t cae_clip_take(const uint8_t *format, size_t fn, const uint8_t *path, size_t pn, uint64_t most) {
  char mime[256];
  int p[2];
  stop(NEWER);
  ended = NOTHING;
  if (!current || !cae_text(mime, sizeof mime, format, fn)) return 1;
  if (!cae_text(job.path, sizeof job.path, path, pn)) return 2;
  unlink(job.path);
  job.out = open(job.path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (job.out < 0) return 2;
  if (pipe2(p, O_CLOEXEC)) {
    close(job.out);
    unlink(job.path);
    return 3;
  }
  fcntl(p[0], F_SETFL, O_NONBLOCK);
  fcntl(p[1], F_SETPIPE_SZ, 1 << 20);  // fewer turns for a large picture; the kernel may say no
  ext_data_control_offer_v1_receive(current, mime, p[1]);
  close(p[1]);  // libwayland holds a copy until the next turn of the loop sends it
  uint64_t now = cae_mono_ns();
  job.pipe = p[0];
  job.got = 0;
  job.most = most;
  job.quiet_at = now + QUIET_MS * 1000000ull;
  job.end_at = now + READ_MS * 1000000ull;
  return 0;
}
// How the last read ended, once: one of the codes above, or 0 while there is nothing to tell.
int32_t cae_clip_taken(uint64_t *bytes) {
  if (job.pipe >= 0) pump();
  int why = ended;
  ended = NOTHING;
  *bytes = job.got;
  return why;
}
int32_t cae_clip_fd(void) { return job.pipe; }
int64_t cae_clip_due(void) {
  deleted();  // asked at every turn of the loop, before the requests of that turn are sent
  if (ended) return 0;
  if (job.pipe < 0) return -1;
  uint64_t now = cae_mono_ns(), at = job.quiet_at < job.end_at ? job.quiet_at : job.end_at;
  return at > now ? (int64_t)(at - now) : 0;
}

// Offer `format`, or every name for plain text if it is one of those.
static void offer(const char *format) {
  source = ext_data_control_manager_v1_create_data_source(manager);
  ext_data_control_source_v1_add_listener(source, &src_l, NULL);
  int place = known(format);
  plain = place >= 0 && place < TEXTS;
  for (int i = 0; plain && i < TEXTS; i++) ext_data_control_source_v1_offer(source, KNOWN[i]);
  if (!plain) ext_data_control_source_v1_offer(source, format);
  ext_data_control_source_v1_offer(source, OWN);
  ext_data_control_device_v1_set_selection(device, source);
}

// 0 done, 1 no display, 2 not offered by the desktop, 3 too long, 4 out of memory, 5 no such format.
int32_t cae_clip_put(const uint8_t *format, size_t fn, const uint8_t *s, size_t n) {
  char mime[256];
  if (n > MOST) return 3;
  if (!cae_text(mime, sizeof mime, format, fn)) return 5;
  int32_t rc = need_device();
  if (rc) return rc;
  char *copy = malloc(n ? n : 1);
  if (!copy) return 4;
  memcpy(copy, s, n);
  withdraw();
  text = copy;
  text_len = n;
  offer(mime);
  return 0;
}
// The same for a file's content. 6: it can't be read.
int32_t cae_clip_put_file(const uint8_t *format, size_t fn, const uint8_t *path, size_t pn) {
  char mime[256], p[4096];
  struct stat st;
  if (!cae_text(mime, sizeof mime, format, fn)) return 5;
  if (!cae_text(p, sizeof p, path, pn)) return 6;
  int32_t rc = need_device();
  if (rc) return rc;
  int fd = open(p, O_RDONLY | O_CLOEXEC | O_NONBLOCK);  // a pipe with no writer must not hold us up
  if (fd < 0) return 6;
  if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
    close(fd);
    return 6;
  }
  withdraw();
  file = fd;
  file_len = st.st_size;
  offer(mime);
  return 0;
}
// The start of the plain text that we offer now, for our own use; 0 if another program has the clipboard.
int64_t cae_clip_own(uint8_t *out, size_t n) {
  if (deleted() || !source || !plain) return 0;
  if (file >= 0) return pread(file, out, n, 0);
  if (text_len < n) n = text_len;
  memcpy(out, text, n);
  return (int64_t)n;
}

void cae_clip_seen(struct wl_registry *r, uint32_t name, const char *iface) {
  if (!manager && !strcmp(iface, ext_data_control_manager_v1_interface.name))
    manager = wl_registry_bind(r, name, &ext_data_control_manager_v1_interface, 1);
}
void cae_clip_lost(void) {
  withdraw();
  drop_device();
  if (manager) ext_data_control_manager_v1_destroy(manager);
  manager = NULL;
}

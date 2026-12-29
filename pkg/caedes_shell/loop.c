// Small system calls the app needs: a private control socket, file watches, clocks, short-lived workers.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <malloc.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/pidfd.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "shell.h"

bool cae_text(char *out, size_t cap, const uint8_t *s, size_t n) {
  if (!n || n >= cap || memchr(s, 0, n)) return false;
  memcpy(out, s, n);
  out[n] = 0;
  return true;
}

static uint64_t clock_ns(clockid_t which) {
  struct timespec t;
  clock_gettime(which, &t);
  return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
uint64_t cae_mono_ns(void) { return clock_ns(CLOCK_MONOTONIC); }
// Counts time asleep, so "return to Home" works after a suspend.
uint64_t cae_now_ns(void) { return clock_ns(CLOCK_BOOTTIME); }
uint64_t cae_epoch(void) { return (uint64_t)time(NULL); }
int32_t cae_utc_offset(void) {
  time_t t = time(NULL);
  struct tm l;
  return localtime_r(&t, &l) ? (int32_t)l.tm_gmtoff : 0;
}

// Unmap the pages of code and constants that opening the panel touched. The kernel keeps them in its
// file cache for as long as it likes, and brings each one back when it is needed.
static int let_go(struct dl_phdr_info *i, size_t n, void *none) {
  (void)n; (void)none;
  uintptr_t page = (uintptr_t)sysconf(_SC_PAGESIZE);
  for (int k = 0; k < i->dlpi_phnum; k++) {
    const ElfW(Phdr) *h = &i->dlpi_phdr[k];
    if (h->p_type != PT_LOAD || h->p_flags & PF_W) continue;
    uintptr_t from = (i->dlpi_addr + h->p_vaddr) & ~(page - 1), to = (i->dlpi_addr + h->p_vaddr + h->p_memsz + page - 1) & ~(page - 1);
    madvise((void *)from, to - from, MADV_DONTNEED);
  }
  return 0;
}
void cae_idle(void) {
  malloc_trim(0);
  dl_iterate_phdr(let_go, NULL);
}

// ---- the control socket

// Listen at `path`, for this user only. -1: failed. -2: another copy already answers there.
int32_t cae_ipc_listen(const uint8_t *path, size_t n) {
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  if (!cae_text(a.sun_path, sizeof a.sun_path, path, n)) return -1;
  // The lock decides who may replace a stale socket, so two copies can't both start.
  char lock[sizeof a.sun_path + 8];
  snprintf(lock, sizeof lock, "%s.lock", a.sun_path);
  int held = open(lock, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (held < 0) return -1;
  if (flock(held, LOCK_EX | LOCK_NB)) {
    close(held);
    return -2;
  }
  unlink(a.sun_path);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  mode_t old = umask(0177);
  bool good = fd >= 0 && !bind(fd, (struct sockaddr *)&a, sizeof a) && !listen(fd, 8);
  umask(old);
  if (good) return fd;  // `held` stays open, and so locked, until exit
  if (fd >= 0) close(fd);
  close(held);
  return -1;
}

// Reads until the other side is done, at most `ms` in all. Sets `*late` if that time ran out.
static size_t read_all(int fd, uint8_t *out, size_t cap, int ms, bool *late) {
  size_t got = 0;
  uint64_t end = cae_mono_ns() + (uint64_t)ms * 1000000u;
  *late = false;
  while (got < cap) {
    uint64_t now = cae_mono_ns();
    struct pollfd p = {.fd = fd, .events = POLLIN};
    int ready = now < end ? poll(&p, 1, (int)((end - now) / 1000000u) + 1) : 0;
    ssize_t k = ready > 0 ? read(fd, out + got, cap - got) : ready;
    if (k < 0 && errno == EINTR) continue;
    *late = ready <= 0;
    if (k <= 0) break;
    got += (size_t)k;
  }
  return got;
}

static int client = -1;
// The next waiting request, or 0. The caller answers it with `cae_ipc_reply`.
size_t cae_ipc_take(int32_t fd, uint8_t *out, size_t cap) {
  client = accept4(fd, NULL, NULL, SOCK_CLOEXEC);
  if (client < 0) return 0;
  struct ucred u;
  socklen_t l = sizeof u;
  if (getsockopt(client, SOL_SOCKET, SO_PEERCRED, &u, &l) || u.uid != getuid()) {
    close(client);
    client = -1;
    return 0;
  }
  bool late;
  return read_all(client, out, cap, 200, &late);
}
void cae_ipc_reply(const uint8_t *s, size_t n) {
  if (client < 0) return;
  struct timeval t = {0, 200000};
  setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof t);
  for (ssize_t w; n && (w = send(client, s, n, MSG_NOSIGNAL)) > 0; s += w) n -= (size_t)w;
  close(client);
  client = -1;
}

// Send one request to a running copy. Returns the answer's length, -1 if none runs, -2 if it is silent.
int64_t cae_ipc_send(const uint8_t *path, size_t pn, const uint8_t *msg, size_t mn, uint8_t *out, size_t cap) {
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  if (!cae_text(a.sun_path, sizeof a.sun_path, path, pn)) return -1;
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return -1;
  int64_t got = -1;
  if (!connect(fd, (struct sockaddr *)&a, sizeof a) && send(fd, msg, mn, MSG_NOSIGNAL) == (ssize_t)mn) {
    bool late;
    shutdown(fd, SHUT_WR);
    got = (int64_t)read_all(fd, out, cap, 3000, &late);
    if (late) got = -2;
  }
  close(fd);
  return got;
}

// ---- file watches

// One inotify descriptor for a few folders. Add each with `cae_watch_add`.
int32_t cae_watch_open(void) { return inotify_init1(IN_CLOEXEC | IN_NONBLOCK); }
int32_t cae_watch_add(int32_t fd, const uint8_t *path, size_t n) {
  char p[4096];
  if (!cae_text(p, sizeof p, path, n)) return -1;
  return inotify_add_watch(fd, p, IN_CLOSE_WRITE | IN_MOVE | IN_DELETE | IN_CREATE | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR);
}
void cae_watch_drop(int32_t fd, int32_t id) { inotify_rm_watch(fd, id); }
// Drains the queue. Each changed name is written as `WATCH NAME\n`. Returns the length; if the
// names do not fit, or the kernel dropped some, the text is `* \n`: anything may have changed.
size_t cae_watch_take(int32_t fd, uint8_t *out, size_t cap) {
  _Alignas(struct inotify_event) char buf[4096];
  size_t used = 0;
  bool all = false;
  for (ssize_t r; (r = read(fd, buf, sizeof buf)) > 0;)
    for (char *p = buf; p < buf + r;) {
      struct inotify_event *e = (struct inotify_event *)(void *)p;
      p += sizeof *e + e->len;
      int w = all ? 0 : snprintf((char *)out + used, cap - used, "%d %s\n", e->wd, e->len ? e->name : "");
      all = all || e->mask & IN_Q_OVERFLOW || w < 0 || (size_t)w >= cap - used;
      if (!all) used += (size_t)w;
    }
  if (!all) return used;
  memcpy(out, "* \n", 3);
  return 3;
}

// ---- workers

// Work that needs much memory for a moment runs in a copy of ourselves, which gives it all back.
// `args` holds the words after `worker`, with a zero byte after each.
int32_t cae_worker_start(const uint8_t *args, size_t n) {
  enum { WORDS = 8 };
  char text[16384];
  const char *argv[WORDS + 3] = {"caedes", "worker"};
  size_t words = 2;
  if (!n || n > sizeof text || args[n - 1]) return -1;
  memcpy(text, args, n);
  for (size_t at = 0; at < n; at += strlen(text + at) + 1) {
    if (words == WORDS + 2) return -1;
    argv[words++] = text + at;
  }
  pid_t p = fork();
  if (p < 0) return -1;
  if (!p) {
    if (close_range(3, ~0u, 0)) _exit(127);
    if (setpriority(PRIO_PROCESS, 0, 10)) {}
    alarm(30);  // whatever goes wrong in there, it ends
    execv("/proc/self/exe", (char *const *)argv);
    _exit(127);
  }
  int fd = pidfd_open(p, 0);
  if (fd < 0) {
    kill(p, SIGKILL);
    waitpid(p, NULL, 0);
  }
  return fd;
}
void cae_worker_done(int32_t fd) {
  siginfo_t i;
  while (waitid(P_PIDFD, (id_t)fd, &i, WEXITED) < 0 && errno == EINTR) {}
  close(fd);
}

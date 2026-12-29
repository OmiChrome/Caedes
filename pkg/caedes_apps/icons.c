// Draws icon files into one block of pixels, in a child process that may crash or hang without harm.
// librsvg, cairo and GObject are opened while running, so that Caedes installs and starts without them.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <png.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

// The app stops the worker after 30 s. Slow icons must not use up the time of the others: each gets a
// short turn, and those that needed more get a longer one once all others are drawn.
enum { FIRST_MS = 100, SECOND_MS = 500, LOAD_MS = 5000, ALL_MS = 20000, MAX_FILE = 8 << 20, MAX_SIDE = 2048 };

typedef struct { double x, y, width, height; } Rect;
static struct {
  void *(*open)(const char *, void **);
  int (*style)(void *, const uint8_t *, size_t, void **);
  int (*draw)(void *, void *, const Rect *, void **);
  void (*unref)(void *);
  void *(*surface)(unsigned char *, int, int, int, int);
  void *(*context)(void *);
  void (*end_context)(void *), (*end_surface)(void *), (*flush)(void *);
} svg;

static int load_svg(void) {
  void *r = dlopen("librsvg-2.so.2", RTLD_NOW), *c = dlopen("libcairo.so.2", RTLD_NOW), *g = dlopen("libgobject-2.0.so.0", RTLD_NOW);
  if (!r || !c || !g) return 0;
  return (svg.open = dlsym(r, "rsvg_handle_new_from_file")) && (svg.style = dlsym(r, "rsvg_handle_set_stylesheet")) &&
         (svg.draw = dlsym(r, "rsvg_handle_render_document")) && (svg.unref = dlsym(g, "g_object_unref")) &&
         (svg.surface = dlsym(c, "cairo_image_surface_create_for_data")) && (svg.context = dlsym(c, "cairo_create")) &&
         (svg.end_context = dlsym(c, "cairo_destroy")) && (svg.end_surface = dlsym(c, "cairo_surface_destroy")) &&
         (svg.flush = dlsym(c, "cairo_surface_flush"));
}

int32_t cae_apps_has_svg(void) { return load_svg(); }

static int draw_svg(const char *path, uint32_t *dst, int size, const char *css) {
  void *err = NULL, *h = svg.open ? svg.open(path, &err) : NULL;  // reads .svgz too
  if (!h) return 0;
  svg.style(h, (const uint8_t *)css, strlen(css), &err);
  memset(dst, 0, (size_t)size * size * 4);  // an earlier try may have left something
  void *s = svg.surface((unsigned char *)dst, 0 /* ARGB32 */, size, size, size * 4), *c = svg.context(s);
  err = NULL;
  int ok = svg.draw(h, c, &(Rect){0, 0, size, size}, &err);
  svg.flush(s); svg.end_context(c); svg.end_surface(s); svg.unref(h);
  return ok;
}

// Shrinks with an area filter on premultiplied colours, centred if the picture is not square.
static int draw_png(const char *path, uint32_t *dst, int size) {
  png_image img = {.version = PNG_IMAGE_VERSION};
  if (!png_image_begin_read_from_file(&img, path)) return 0;
  img.format = PNG_FORMAT_RGBA;
  if (img.width > MAX_SIDE || img.height > MAX_SIDE) { png_image_free(&img); return 0; }
  uint8_t *px = malloc(PNG_IMAGE_SIZE(img));
  if (!px || !png_image_finish_read(&img, NULL, px, 0, NULL)) { png_image_free(&img); free(px); return 0; }
  int w = (int)img.width, h = (int)img.height, side = w > h ? w : h;
  double step = (double)side / size, ox = (side - w) / 2.0, oy = (side - h) / 2.0, n = step * step;
  for (int y = 0; y < size; y++)
    for (int x = 0; x < size; x++) {
      double x0 = x * step - ox, x1 = x0 + step, y0 = y * step - oy, y1 = y0 + step, a = 0, r = 0, g = 0, b = 0;
      for (int sy = y0 < 0 ? 0 : (int)y0; sy < y1 && sy < h; sy++) {
        double wy = (y1 < sy + 1 ? y1 : sy + 1) - (y0 > sy ? y0 : sy);
        for (int sx = x0 < 0 ? 0 : (int)x0; sx < x1 && sx < w; sx++) {
          double k = wy * ((x1 < sx + 1 ? x1 : sx + 1) - (x0 > sx ? x0 : sx));
          const uint8_t *p = px + ((size_t)sy * w + sx) * 4;
          double al = p[3] / 255.0;
          a += k * p[3]; r += k * p[0] * al; g += k * p[1] * al; b += k * p[2] * al;
        }
      }
      dst[y * size + x] = (uint32_t)(a / n + .5) << 24 | (uint32_t)(r / n + .5) << 16 | (uint32_t)(g / n + .5) << 8 | (uint32_t)(b / n + .5);
    }
  free(px);
  return 1;
}

static int draw(const char *path, uint32_t *dst, int size, const char *css) {
  static const uint8_t sign[8] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
  uint8_t head[8] = {0};
  struct stat st;
  int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);  // a pipe with no writer must not hold us up
  if (fd < 0) return 0;
  int ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size <= MAX_FILE && read(fd, head, 8) == 8;
  close(fd);
  if (!ok) return 0;
  return memcmp(head, sign, 8) ? draw_svg(path, dst, size, css) : draw_png(path, dst, size);
}

static long long now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

// One child draws every icon marked 2. When one kills it or takes longer than `limit`, the next child
// goes on after that one. Returns the errno of a failure that is not an icon's.
static int draw_round(const char **path, size_t count, uint32_t size, const char *style, uint8_t *shared, uint8_t *out,
                      uint8_t *ok, int limit, long long end) {
  size_t one = (size_t)size * size * 4, at = 0;
  for (;;) {
    while (at < count && ok[at] != 2) at++;
    if (at == count || now_ms() >= end) return 0;
    int p[2];
    if (pipe2(p, O_CLOEXEC)) return errno;
    pid_t child = fork();
    if (!child) {
      setrlimit(RLIMIT_AS, &(struct rlimit){1u << 30, 1u << 30});
      setrlimit(RLIMIT_CORE, &(struct rlimit){0, 0});
      load_svg();
      uint8_t r = 2;  // ready: loading the libraries does not count as time of an icon
      if (write(p[1], &r, 1) != 1) _exit(1);
      for (size_t i = at; i < count; i++) {
        if (ok[i] != 2) continue;
        r = (uint8_t)draw(path[i], (uint32_t *)(shared + i * one), (int)size, style);
        if (write(p[1], &r, 1) != 1) _exit(1);
      }
      _exit(0);
    }
    close(p[1]);
    if (child < 0) { int code = errno; close(p[0]); return code; }
    int ready = 0, got = 1;
    while (at < count) {
      uint8_t r;
      long long left = end - now_ms(), wait = ready ? limit : LOAD_MS;
      got = poll(&(struct pollfd){p[0], POLLIN, 0}, 1, left < 0 ? 0 : (int)(left < wait ? left : wait));
      if (got < 0 && errno == EINTR) continue;
      if (got <= 0 || read(p[0], &r, 1) != 1) break;
      if (r == 2) { ready = 1; continue; }
      if (r) memcpy(out + at * one, shared + at * one, one);
      ok[at++] = r;
      while (at < count && ok[at] != 2) at++;
    }
    close(p[0]);
    kill(child, SIGKILL);
    while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {}
    if (!ready) return now_ms() < end ? ECHILD : 0;
    if (at < count) {
      if (got) ok[at] = 0;  // it died: that is the icon's fault, and trying again would not help
      at++;
    }
  }
}

// `paths` holds `okn` paths, each ended by a zero byte. Pixels go to `out`, one square after another;
// `ok[i]` is 1 if icon i was drawn, 0 if it can't be, 2 if there was no time. Returns 0, or the errno that kept everything from working.
int32_t cae_apps_draw(const uint8_t *paths, size_t pn, uint32_t size, const uint8_t *css, size_t cn, uint8_t *out, size_t on,
                      uint8_t *ok, size_t okn) {
  size_t one = (size_t)size * size * 4, count = 0;
  for (size_t i = 0; i < pn; i++) count += !paths[i];
  if (!size || size > 512 || count != okn || on != one * count || (pn && paths[pn - 1])) return EINVAL;
  memset(ok, 2, okn);
  if (!count) return 0;
  char *style = strndup((const char *)css, cn);
  const char **path = calloc(count, sizeof *path);
  uint8_t *shared = mmap(NULL, on, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  int code = 0;
  if (!style || !path || shared == MAP_FAILED) { code = ENOMEM; goto out; }
  for (size_t i = 0, at = 0; i < count; i++, at += strlen((const char *)paths + at) + 1) path[i] = (const char *)paths + at;
  long long end = now_ms() + ALL_MS;
  for (int round = 0; round < 2 && !code; round++)
    code = draw_round(path, count, size, style, shared, out, ok, round ? SECOND_MS : FIRST_MS, end);
out:
  if (shared != MAP_FAILED) munmap(shared, on);
  free(style); free(path);
  return code;
}

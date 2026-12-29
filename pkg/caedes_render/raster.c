// Turns a draw list (`cae.Op`) into premultiplied ARGB pixels. It redraws only the horizontal
// bands whose steps changed since the last frame. No layout and no product logic here.
#define _GNU_SOURCE
#include <fcntl.h>
#include <math.h>
#include <stdbool.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include "raster.h"

struct canvas cv;

static int pictures[2] = {-1, -1};

// ---- blending

static inline uint32_t premul(uint32_t c) {
  uint32_t a = c >> 24;
  uint32_t rb = (c & 0xff00ff) * a + 0x800080, g = ((c >> 8) & 0xff) * a + 0x80;
  rb = ((rb + ((rb >> 8) & 0xff00ff)) >> 8) & 0xff00ff;
  g = ((g + (g >> 8)) >> 8) & 0xff;
  return a << 24 | rb | g << 8;
}
static inline uint32_t scale(uint32_t p, uint32_t a) {  // a in 0..255
  uint32_t rb = (p & 0xff00ff) * a + 0x800080, ag = ((p >> 8) & 0xff00ff) * a + 0x800080;
  rb = ((rb + ((rb >> 8) & 0xff00ff)) >> 8) & 0xff00ff;
  ag = (ag + ((ag >> 8) & 0xff00ff)) & 0xff00ff00;
  return rb | ag;
}
static inline uint32_t over(uint32_t dst, uint32_t src) { return src + scale(dst, 255 - (src >> 24)); }

void span(int32_t x, int32_t y, int32_t n, uint32_t p) {
  if (y < cv.y0 || y >= cv.y1) return;
  if (x < cv.x0) { n -= cv.x0 - x; x = cv.x0; }
  if (x + n > cv.x1) n = cv.x1 - x;
  uint32_t *d = cv.px + (size_t)y * (size_t)cv.w + x;
  if (p >> 24 == 255) for (int32_t i = 0; i < n; i++) d[i] = p;
  else for (int32_t i = 0; i < n; i++) d[i] = over(d[i], p);
}
static inline void dot(int32_t x, int32_t y, uint32_t p, float cover) {
  if (cover <= 0 || x < cv.x0 || x >= cv.x1 || y < cv.y0 || y >= cv.y1) return;
  uint32_t *d = cv.px + (size_t)y * (size_t)cv.w + x;
  *d = over(*d, cover >= 1 ? p : scale(p, (uint32_t)(cover * 255 + 0.5f)));
}
void blit_mask(int32_t x, int32_t y, int32_t w, int32_t h, int32_t pitch, const uint8_t *m, uint32_t color) {
  uint32_t p = premul(color);
  for (int32_t j = 0; j < h; j++) {
    int32_t yy = y + j;
    if (yy < cv.y0 || yy >= cv.y1) continue;
    uint32_t *d = cv.px + (size_t)yy * (size_t)cv.w;
    for (int32_t i = 0; i < w; i++) {
      uint8_t a = m[j * pitch + i];
      int32_t xx = x + i;
      if (!a || xx < cv.x0 || xx >= cv.x1) continue;
      d[xx] = over(d[xx], a == 255 ? p : scale(p, a));
    }
  }
}
void blit_argb(int32_t x, int32_t y, int32_t w, int32_t h, int32_t stride, const uint32_t *s) {
  for (int32_t j = 0; j < h; j++) {
    int32_t yy = y + j;
    if (yy < cv.y0 || yy >= cv.y1) continue;
    uint32_t *d = cv.px + (size_t)yy * (size_t)cv.w;
    for (int32_t i = 0; i < w; i++) {
      int32_t xx = x + i;
      uint32_t p = s[j * stride + i];
      if (p >> 24 && xx >= cv.x0 && xx < cv.x1) d[xx] = over(d[xx], p);
    }
  }
}

// ---- shapes

// Signed distance to a rounded rectangle; negative inside.
static float shape_dist(float px, float py, float w, float h, float r) {
  float cx = fabsf(px - w / 2) - (w / 2 - r), cy = fabsf(py - h / 2) - (h / 2 - r);
  return hypotf(fmaxf(cx, 0), fmaxf(cy, 0)) + fminf(fmaxf(cx, cy), 0) - r;
}
static float cover(const struct op *o, int32_t i, int32_t j) {
  return fminf(fmaxf(0.5f - shape_dist((float)i + 0.5f, (float)j + 0.5f, (float)o->w, (float)o->h, (float)o->a), 0), 1);
}
static uint32_t between(uint32_t a, uint32_t b, float t) {
  uint32_t out = 0;
  for (int s = 0; s < 32; s += 8) {
    float x = (float)(a >> s & 255), y = (float)(b >> s & 255);
    out |= (uint32_t)(x + (y - x) * t + 0.5f) << s;
  }
  return out;
}
// The colour of row `j`: plain, or from `color` down to `color2`, by way of `mask` at 60 percent.
static uint32_t shade(const struct op *o, int32_t j) {
  if (!o->color2) return premul(o->color);
  float t = o->h > 1 ? (float)j / (float)(o->h - 1) : 0;
  if (!o->mask) return premul(between(o->color, o->color2, t));
  uint32_t mid = (uint32_t)o->mask;
  return premul(t < 0.6f ? between(o->color, mid, t / 0.6f) : between(mid, o->color2, (t - 0.6f) / 0.4f));
}
static void fill(const struct op *o) {
  for (int32_t j = 0; j < o->h; j++) {
    int32_t y = o->y + j;
    if (y < cv.y0 || y >= cv.y1) continue;
    uint32_t p = shade(o, j);
    int32_t e = j >= o->a && j < o->h - o->a ? 0 : o->a < o->w / 2 ? o->a : o->w / 2;
    for (int32_t i = 0; i < e; i++) {
      float c = cover(o, i, j);
      dot(o->x + i, y, p, c);
      dot(o->x + o->w - 1 - i, y, p, c);
    }
    span(o->x + e, y, o->w - 2 * e, p);
  }
}
static void stroke(const struct op *o) {
  uint32_t p = premul(o->color);
  float lw = (float)o->b / 64.0f;
  int32_t t = (int32_t)ceilf(lw) + 1, edge = o->a > t ? o->a : t;
  for (int32_t j = 0; j < o->h; j++) {
    int32_t y = o->y + j;
    if (y < cv.y0 || y >= cv.y1) continue;
    bool full = j < edge || j >= o->h - edge;
    for (int32_t i = 0; i < o->w; i++) {
      if (!full && i == t) i = o->w - t;
      if (full && i == edge && j >= t && j < o->h - t) i = o->w - edge;
      float d = shape_dist((float)i + 0.5f, (float)j + 0.5f, (float)o->w, (float)o->h, (float)o->a);
      float outer = fminf(fmaxf(0.5f - d, 0), 1), inner = fminf(fmaxf(0.5f - (d + lw), 0), 1);
      dot(o->x + i, y, p, outer - inner);
    }
  }
}
// The light on the upper (`b` > 0) or lower edge of a rounded shape: what it covers and does not when moved by `b` rows.
static void shine(const struct op *o) {
  uint32_t p = premul(o->color);
  int32_t n = (o->b < 0 ? -o->b : o->b) + o->a;
  for (int32_t k = 0; k < n && k < o->h; k++) {
    int32_t j = o->b > 0 ? k : o->h - 1 - k, y = o->y + j;
    if (y < cv.y0 || y >= cv.y1) continue;
    for (int32_t i = 0; i < o->w; i++) {
      if (k >= n - o->a && i == o->a) i = o->w - o->a;
      dot(o->x + i, y, p, cover(o, i, j) - cover(o, i, j - o->b));
    }
  }
}
// Blood in a glass. Its surface is flat at `b` rows from the top and climbs to the top at both sides, over `a`
// columns, as a quarter of an ellipse. `len` 0 fills it, else the surface is a line of `len` / 64 pixels.
static void pool(const struct op *o) {
  struct op body = {.y = o->y, .w = o->w, .h = o->h, .a = (int32_t)o->from};  // the panel's lower corners
  float rx = (float)o->a, ry = (float)o->b, half = (float)o->len / 128.0f;
  int32_t flat = o->b + (o->len ? 2 : 1);
  for (int32_t j = 0; j < o->h && (!o->len || j <= flat); j++) {
    int32_t y = o->y + j;
    if (y < cv.y0 || y >= cv.y1) continue;
    uint32_t p = shade(o, j);
    int32_t e = j <= flat || j >= o->h - body.a ? (o->a > body.a ? o->a : body.a) : 0;
    for (int32_t i = 0; i < e; i++) {
      float t = fmaxf(rx - (float)i - 0.5f, 0) / rx, root = __builtin_elementwise_sqrt(1 - t * t);
      float d = ((float)j + 0.5f - ry * root) / hypotf(1, ry / rx * t / root);
      float c = o->len ? half + 0.5f - fabsf(d) : 0.5f + d;
      c = fminf(fmaxf(c, 0), 1) * (j > flat ? cover(&body, i, j) : 1);
      dot(o->x + i, y, p, c);
      dot(o->x + o->w - 1 - i, y, p, c);
    }
    float d = (float)j + 0.5f - ry, c = o->len ? half + 0.5f - fabsf(d) : 0.5f + d;
    if (c > 0) span(o->x + e, y, o->w - 2 * e, c >= 1 ? p : scale(p, (uint32_t)(c * 255 + 0.5f)));
  }
}
// Read row by row, never mapped: mapping would charge the whole file to our memory.
static void image(const struct op *o) {
  uint32_t row[1024];
  if (o->a < 0 || o->a > 1 || pictures[o->a] < 0 || o->w <= 0 || o->w > 1024 || o->h <= 0 || o->h > 4096) return;
  if (o->from > INT64_MAX / 2) return;
  ssize_t len = (ssize_t)o->w * 4;
  for (int32_t j = 0; j < o->h; j++) {
    if (o->y + j < cv.y0 || o->y + j >= cv.y1) continue;
    if (pread(pictures[o->a], row, (size_t)len, (off_t)o->from + (off_t)j * len) != len) return;
    blit_argb(o->x, o->y + j, o->w, 1, o->w, row);
  }
}

// ---- frames

static uint64_t mix(uint64_t h, uint64_t v) { h ^= v; h *= 0x9E3779B97F4A7C15u; return h ^ (h >> 29); }
static uint64_t op_hash(const struct op *o, const uint8_t *text, size_t tn) {
  uint64_t h = 0x243F6A8885A308D3u, part[sizeof *o / 8];
  _Static_assert(sizeof *o == 56, "cae.Op layout");
  memcpy(part, o, sizeof part);
  if (o->kind == OP_TEXT || o->kind == OP_PATH) part[5] = 0;  // where the text sits in the buffer does not matter
  for (size_t i = 0; i < sizeof part / 8; i++) h = mix(h, part[i]);
  if ((o->kind == OP_TEXT || o->kind == OP_PATH) && o->from <= tn && o->len <= tn - o->from) {
    const uint8_t *s = text + o->from;
    for (uint32_t i = 0; i < o->len; i += 8) {
      uint64_t v = 0;
      memcpy(&v, s + i, o->len - i < 8 ? o->len - i : 8);
      h = mix(h, v);
    }
  }
  return h;
}

// The rows a step can touch. Text reaches above and below its baseline by its size.
static void reach(const struct op *o, int32_t *y0, int32_t *y1) {
  *y0 = o->y - 1; *y1 = o->y + o->h + 1;
  if (o->kind == OP_TEXT) { int32_t s = o->a / 64 + 2; *y0 = o->y - s - s / 4; *y1 = o->y + s / 2; }
  if (o->kind == OP_PATH) { *y0 = o->y - 2; *y1 = o->y + o->w + 2; }
  if (o->kind == OP_CLIP) { *y0 = -100000; *y1 = 100000; }
}

// Draws into `w` by `h` pixels at `px`. `bands` keeps one hash per 8 rows between calls; pass
// zeroes to draw everything. Returns the damaged rows as (first << 32 | end), or 0 for none.
uint64_t cae_raster(uint64_t px, int32_t w, int32_t h, const struct op *ops, size_t n, const uint8_t *text,
                    size_t tn, uint64_t *bands, size_t bn) {
  if (!px || w <= 0 || h <= 0 || (size_t)((h + 7) / 8) > bn || bn > 512) return 0;
  int32_t nb = (h + 7) / 8;
  uint64_t now[512];
  for (int32_t i = 0; i < nb; i++) now[i] = 1;
  for (size_t k = 0; k < n; k++) {
    int32_t y0, y1;
    reach(&ops[k], &y0, &y1);
    y0 = y0 < 0 ? 0 : y0 / 8;
    y1 = y1 > h ? nb : (y1 + 7) / 8;
    uint64_t hsh = y0 < y1 ? op_hash(&ops[k], text, tn) : 0;
    for (int32_t i = y0; i < y1; i++) now[i] = mix(now[i], hsh);
  }
  int32_t first = -1, end = 0;
  cv.px = (uint32_t *)(uintptr_t)px; cv.w = w; cv.h = h;
  for (int32_t i = 0; i < nb;) {
    if (now[i] == bands[i]) { i++; continue; }
    int32_t j = i;
    while (j < nb && now[j] != bands[j]) { bands[j] = now[j]; j++; }
    int32_t top = i * 8, bottom = j * 8 < h ? j * 8 : h;
    if (first < 0) first = top;
    end = bottom;
    cv.x0 = 0; cv.x1 = w; cv.y0 = top; cv.y1 = bottom;
    for (int32_t y = top; y < bottom; y++) memset(cv.px + (size_t)y * (size_t)w, 0, (size_t)w * 4);
    for (size_t k = 0; k < n; k++) {
      const struct op *o = &ops[k];
      int32_t y0, y1;
      reach(o, &y0, &y1);
      if (y1 <= top || y0 >= bottom) continue;
      switch (o->kind) {
        case OP_FILL: fill(o); break;
        case OP_STROKE: stroke(o); break;
        case OP_SHINE: shine(o); break;
        case OP_POOL: pool(o); break;
        case OP_IMAGE: image(o); break;
        case OP_TEXT: if (o->from <= tn && o->len <= tn - o->from) text_draw(o, text + o->from); break;
        case OP_PATH: if (o->from <= tn && o->len <= tn - o->from) path_draw(o, (const char *)text + o->from); break;
        case OP_CLIP:
          cv.x0 = 0; cv.x1 = w; cv.y0 = top; cv.y1 = bottom;
          if (o->w > 0) {
            if (o->x > cv.x0) cv.x0 = o->x;
            if (o->x + o->w < cv.x1) cv.x1 = o->x + o->w;
            if (o->y > cv.y0) cv.y0 = o->y;
            if (o->y + o->h < cv.y1) cv.y1 = o->y + o->h;
          }
          break;
        default: break;
      }
    }
    i = j;
  }
  return first < 0 ? 0 : (uint64_t)(uint32_t)first << 32 | (uint32_t)end;
}

// Draw pictures of this slot from a file of prepared pixels. An empty path lets go of it.
int32_t cae_picture(uint32_t slot, const uint8_t *path, size_t n) {
  if (slot > 1) return 0;
  if (pictures[slot] >= 0) close(pictures[slot]);
  pictures[slot] = -1;
  char p[4096];
  if (!n || n >= sizeof p) return 0;
  memcpy(p, path, n); p[n] = 0;
  int fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  struct stat st;
  if (fd >= 0 && (fstat(fd, &st) || !S_ISREG(st.st_mode))) { close(fd); fd = -1; }
  pictures[slot] = fd;
  return fd >= 0;
}

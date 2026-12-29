// Decodes one picture and shrinks it to preview size, in a process that ends right afterwards. The JPEG and
// WebP decoders are opened while running, so that the resident program never loads them.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <math.h>
#include <png.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

enum { UNREAD = 1, NO_LIBRARY, DAMAGED, TOO_LARGE, UNWRITTEN };
// Pictures wider or higher than this are refused.
enum { MOST_SIDE = 65535 };
// Bytes of a picture that has to be in memory whole: an interlaced PNG, or a JPEG at the size it is decoded to.
enum { MOST_WHOLE = 40 << 20 };

// ---- shrinking: rows come in from top to bottom, and each output pixel is the mean of what it covers

static struct {
  uint32_t *px;                    // the whole result, box_w by box_h
  int box_w, box_h, x0, y0, w, h;  // where the picture lies in it
  int sw, sh, row, out;            // source size, next source row, next output row
  float *line, *sum;               // one source row and one output row; premultiplied b g r a for each output pixel
} fit;

static int fit_start(int sw, int sh) {
  if (sw < 1 || sh < 1 || sw > MOST_SIDE || sh > MOST_SIDE) return TOO_LARGE;
  double k = (double)fit.box_w / sw, v = (double)fit.box_h / sh;
  if (v < k) k = v;
  if (k > 1) k = 1;
  fit.w = (int)(sw * k + 0.5);
  fit.h = (int)(sh * k + 0.5);
  if (fit.w < 1) fit.w = 1;
  if (fit.h < 1) fit.h = 1;
  fit.x0 = (fit.box_w - fit.w) / 2;
  fit.y0 = (fit.box_h - fit.h) / 2;
  fit.sw = sw;
  fit.sh = sh;
  fit.line = calloc((size_t)fit.w * 4, sizeof(float));
  fit.sum = calloc((size_t)fit.w * 4, sizeof(float));
  return fit.line && fit.sum ? 0 : TOO_LARGE;
}

static uint32_t byte_of(float v) { return v >= 254.5f ? 255 : (uint32_t)(v + 0.5f); }

static void fit_emit(void) {
  uint32_t *d = fit.px + (size_t)(fit.y0 + fit.out++) * (size_t)fit.box_w + fit.x0;
  for (int x = 0; x < fit.w; x++) {
    const float *s = fit.sum + 4 * x;
    d[x] = byte_of(s[3]) << 24 | byte_of(s[2]) << 16 | byte_of(s[1]) << 8 | byte_of(s[0]);
  }
}

// Adds this share of a source pixel, straight b g r a, to an output pixel.
static void add(float *to, const uint8_t *p, double share) {
  float a = (float)share * (float)p[3], k = a / 255.0f;
  to[0] += k * (float)p[0];
  to[1] += k * (float)p[1];
  to[2] += k * (float)p[2];
  to[3] += a;
}

static void fit_row(const uint8_t *s) {
  if (fit.out >= fit.h) return;
  // A picture is never enlarged, so a source pixel lies on two output pixels at most, and a row on two rows.
  double kx = (double)fit.w / fit.sw, ky = (double)fit.h / fit.sh;
  memset(fit.line, 0, (size_t)fit.w * 4 * sizeof(float));
  for (int i = 0; i < fit.sw; i++, s += 4) {
    double from = i * kx, to = (i + 1) * kx;
    int x = (int)from;
    double over = to - (x + 1);
    if (over > 0 && x + 1 < fit.w) {
      add(fit.line + 4 * x, s, kx - over);
      add(fit.line + 4 * x + 4, s, over);
    } else {
      add(fit.line + 4 * x, s, kx);
    }
  }
  double over = (fit.row + 1) * ky - (fit.out + 1);
  int full = over > -1e-6 || fit.row + 1 == fit.sh;
  float mine = (float)(over > 0 ? ky - over : ky), rest = (float)(over > 0 ? over : 0);
  for (int i = 0; i < fit.w * 4; i++) fit.sum[i] += fit.line[i] * mine;
  fit.row++;
  if (!full) return;
  fit_emit();
  for (int i = 0; i < fit.w * 4; i++) fit.sum[i] = fit.line[i] * rest;
}

// ---- PNG, row by row

// libpng's own handlers would print, and pictures of the user are nobody's business.
static void png_bad(png_structp p, png_const_charp why) { (void)why; png_longjmp(p, 1); }
static void png_quiet(png_structp p, png_const_charp why) { (void)p; (void)why; }

static int draw_png(uint8_t *data, size_t n) {
  FILE *f = fmemopen(data, n, "rb");
  png_structp p = f ? png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, png_bad, png_quiet) : NULL;
  png_infop i = p ? png_create_info_struct(p) : NULL;
  if (!i) return TOO_LARGE;
  if (setjmp(png_jmpbuf(p))) return fit.out ? 0 : DAMAGED;  // one that is cut short shows as far as it goes
  png_init_io(p, f);
  png_set_user_limits(p, MOST_SIDE, MOST_SIDE);
  png_read_info(p, i);
  size_t w = png_get_image_width(p, i), h = png_get_image_height(p, i);
  int whole = png_get_interlace_type(p, i) != PNG_INTERLACE_NONE;
  if (whole && w * h > MOST_WHOLE / 4) return TOO_LARGE;
  png_set_expand(p);
  png_set_strip_16(p);
  png_set_gray_to_rgb(p);
  png_set_bgr(p);
  png_set_add_alpha(p, 255, PNG_FILLER_AFTER);
  int passes = png_set_interlace_handling(p);
  png_read_update_info(p, i);
  if (png_get_rowbytes(p, i) != w * 4) return DAMAGED;
  int code = fit_start((int)w, (int)h);
  uint8_t *px = calloc(whole ? h : 1, w * 4);
  if (code || !px) return TOO_LARGE;
  for (int k = 1; k < passes; k++)
    for (size_t y = 0; y < h; y++) png_read_row(p, px + y * w * 4, NULL);
  for (size_t y = 0; y < h; y++) {
    uint8_t *row = px + (whole ? y * w * 4 : 0);
    png_read_row(p, row, NULL);
    fit_row(row);
  }
  return 0;
}

// ---- JPEG, decoded at the smallest eighth that is still large enough

static int draw_jpeg(const uint8_t *data, size_t n) {
  void *l = dlopen("libturbojpeg.so.0", RTLD_NOW);
  void *(*make)(void);
  int (*head)(void *, const unsigned char *, unsigned long, int *, int *, int *, int *);
  int (*decode)(void *, const unsigned char *, unsigned long, unsigned char *, int, int, int, int, int);
  if (!l || !(*(void **)&make = dlsym(l, "tjInitDecompress")) || !(*(void **)&head = dlsym(l, "tjDecompressHeader3")) ||
      !(*(void **)&decode = dlsym(l, "tjDecompress2"))) return NO_LIBRARY;
  void *t = make();
  int w, h, sub, space;
  if (!t) return TOO_LARGE;
  if (head(t, data, n, &w, &h, &sub, &space) || w < 1 || h < 1) return DAMAGED;
  int num = 8;
#define SCALED(v, k) (((v) * (k) + 7) / 8)
  for (int k = 1; k < 8; k *= 2)
    if (SCALED(w, k) >= fit.box_w || SCALED(h, k) >= fit.box_h) { num = k; break; }
  int sw = SCALED(w, num), sh = SCALED(h, num);
  int code = fit_start(sw, sh);
  if (code) return code;
  if ((uint64_t)sw * (uint64_t)sh > MOST_WHOLE / 4) return TOO_LARGE;
  uint8_t *px = calloc((size_t)sh, (size_t)sw * 4);
  if (!px) return TOO_LARGE;
  // 8: TJPF_BGRA. The answer also counts warnings, such as a file cut short, so the picture decides.
  decode(t, data, n, px, sw, sw * 4, sh, 8, 0);
  int any = 0;
  for (size_t i = 3; i < (size_t)sw * (size_t)sh * 4 && !any; i += 4) any = px[i];
  if (!any) return DAMAGED;
  for (int y = 0; y < sh; y++) fit_row(px + (size_t)y * (size_t)sw * 4);
  return 0;
}

// ---- WebP, which scales while it decodes. The structures are those of its stable interface, 0x02xx.

struct webp_in { int width, height, has_alpha, has_animation, format; uint32_t pad[5]; };
struct webp_out {
  int colorspace, width, height, external;
  union { struct { uint8_t *rgba; int stride; size_t size; } rgb; struct { uint8_t *p[4]; int stride[4]; size_t size[4]; } yuva; } u;
  uint32_t pad[4];
  uint8_t *mine;
};
struct webp_how { int no_filter, no_fancy, crop, left, top, cw, ch, scale, sw, sh, threads, dither, flip, dither_alpha; uint32_t pad[5]; };
struct webp { struct webp_in in; struct webp_out out; struct webp_how how; };

static int draw_webp(const uint8_t *data, size_t n) {
  void *l = dlopen("libwebp.so.7", RTLD_NOW);
  int (*init)(struct webp *, int), (*look)(const uint8_t *, size_t, struct webp_in *, int), (*decode)(const uint8_t *, size_t, struct webp *);
  if (!l || !(*(void **)&init = dlsym(l, "WebPInitDecoderConfigInternal")) || !(*(void **)&look = dlsym(l, "WebPGetFeaturesInternal")) ||
      !(*(void **)&decode = dlsym(l, "WebPDecode"))) return NO_LIBRARY;
  struct webp c;
  if (!init(&c, 0x0209)) return NO_LIBRARY;
  if (look(data, n, &c.in, 0x0209)) return DAMAGED;
  int code = fit_start(c.in.width, c.in.height);
  if (code) return code;
  c.how.scale = 1; c.how.sw = fit.w; c.how.sh = fit.h;
  c.out.colorspace = 8;  // MODE_bgrA: premultiplied
  c.out.external = 1;
  c.out.u.rgb.rgba = (uint8_t *)(fit.px + (size_t)fit.y0 * (size_t)fit.box_w + fit.x0);
  c.out.u.rgb.stride = fit.box_w * 4;
  c.out.u.rgb.size = (size_t)fit.box_w * 4 * (size_t)(fit.h - 1) + (size_t)fit.w * 4;
  return decode(data, n, &c) ? DAMAGED : 0;
}

// Round the corners of the picture, not of the box it stands in: 8 units where the pane is 488 wide.
static void round_off(void) {
  int r = fit.box_w / 61;
  if (r > fit.w / 2) r = fit.w / 2;
  if (r > fit.h / 2) r = fit.h / 2;
  for (int j = 0; j < r; j++)
    for (int i = 0; i < r; i++) {
      float x = (float)(r - i) - 0.5f, y = (float)(r - j) - 0.5f, k = (float)r + 0.5f - __builtin_elementwise_sqrt(x * x + y * y);
      if (k >= 1) continue;
      for (int c = 0; c < 4; c++) {
        uint8_t *p = (uint8_t *)&fit.px[(size_t)(fit.y0 + (c & 2 ? fit.h - 1 - j : j)) * (size_t)fit.box_w + (size_t)(fit.x0 + (c & 1 ? fit.w - 1 - i : i))];
        for (int b = 0; b < 4; b++) p[b] = k <= 0 ? 0 : (uint8_t)((float)p[b] * k);
      }
    }
}

// ---- the whole

static int write_out(const char *to, size_t len) {
  char temp[4200];
  if (snprintf(temp, sizeof temp, "%s.new", to) >= (int)sizeof temp) return UNWRITTEN;
  unlink(temp);
  int fd = open(temp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (fd < 0) return UNWRITTEN;
  size_t at = 0;
  while (at < len) {
    ssize_t w = write(fd, (const char *)fit.px + at, len - at);
    if (w <= 0) break;
    at += (size_t)w;
  }
  if (close(fd) || at < len || rename(temp, to)) { unlink(temp); return UNWRITTEN; }
  return 0;
}

int32_t cae_clip_picture(const uint8_t *from, size_t fn, const uint8_t *to, size_t tn, int32_t w, int32_t h) {
  char in[4096], out[4096];
  if (!fn || fn >= sizeof in || !tn || tn >= sizeof out || w < 1 || h < 1 || w > 1024 || h > 4096) return UNREAD;
  memcpy(in, from, fn);
  in[fn] = 0;
  memcpy(out, to, tn);
  out[tn] = 0;
  // A file made to use up memory or time ends this process, not the user's patience.
  setrlimit(RLIMIT_DATA, &(struct rlimit){56u << 20, 56u << 20});
  setrlimit(RLIMIT_CPU, &(struct rlimit){10, 10});
  setrlimit(RLIMIT_CORE, &(struct rlimit){0, 0});
  struct stat st;
  int fd = open(in, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (fd < 0) return UNREAD;
  if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 16 || st.st_size > 32 << 20) { close(fd); return UNREAD; }
  size_t n = (size_t)st.st_size;
  uint8_t *data = mmap(NULL, n, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  if (data == MAP_FAILED) return UNREAD;
  size_t len = (size_t)w * (size_t)h * 4;
  fit.box_w = w;
  fit.box_h = h;
  fit.px = calloc(1, len);
  int code = !fit.px ? TOO_LARGE
             : !memcmp(data, "\x89PNG", 4) ? draw_png(data, n)
             : !memcmp(data, "\xff\xd8\xff", 3) ? draw_jpeg(data, n)
             : !memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WEBP", 4) ? draw_webp(data, n)
                                                                        : NO_LIBRARY;
  if (!code) round_off();
  if (!code) code = write_out(out, len);
  // The item may have been deleted meanwhile. Who deletes it removes the item first and then looks for
  // previews, so one of us two sees this one.
  if (!code && access(in, F_OK)) { unlink(out); code = UNREAD; }
  return code;
}

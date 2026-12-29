// Text for the software rasteriser: Fontconfig picks files, HarfBuzz shapes, FreeType draws
// coverage, and a fixed-size cache keeps the glyphs. Single thread only.
//
// Memory rules: font files are mapped read-only once and shared by FreeType and HarfBuzz, so no
// table is copied. Fontconfig runs in a short-lived child. `cae_text_trim` frees everything but
// the font paths; the next use opens the faces again.
#define _GNU_SOURCE
#include <fcntl.h>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include <harfbuzz/hb-ot.h>
#include <harfbuzz/hb.h>
#include <limits.h>
#include <malloc.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_OUTLINE_H
#include "raster.h"

enum { MAIN = 3, FALLBACK = 8, FACES = MAIN + FALLBACK };
enum { MAX_CHARS = 1024, MAX_BYTES = 4096, AXES = 16, LOOKUPS = 64 };
enum { CACHE = 256 * 1024, BUCKETS = 1024 };

// A font file and the instance of it we want. Only `path`, `index`, `vars` and `bold` outlive a trim.
struct face {
  char *path, *vars;
  int index;         // low 16 bits: font in the file; high bits: named instance, counted from 1
  bool bold, colour;  // bold: thicken a font that has no bold of its own
  void *map;
  size_t len;
  FT_Face ft;
  hb_font_t *hb;
  int32_t size;  // what `ft` is set to now, 1/64 px
};
static struct face faces[FACES];
static int nfall;
static FT_Library ftlib;
static hb_buffer_t *buf;

static uint32_t missing[128];  // characters no installed font has; top bit: not in colour
static int lookups;            // Fontconfig searches since the last trim

// ---- glyph cache: buckets, then glyphs one after another. When full it starts over.

struct glyph {
  uint64_t key;
  uint32_t next;
  uint32_t colour;  // 1: premultiplied ARGB, 0: coverage
  int16_t left, top;
  uint16_t w, h;
};
static uint8_t *cache;
static uint32_t used;

static void cache_clear(void) {
  if (cache) memset(cache, 0, BUCKETS * 4);
  used = BUCKETS * 4;
}
static bool cache_open(void) {
  if (cache) return true;
  void *m = mmap(NULL, CACHE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  cache = m == MAP_FAILED ? NULL : m;
  used = BUCKETS * 4;
  return cache;
}
static inline uint32_t *bucket(uint64_t key) { return (uint32_t *)(void *)cache + ((key * 0x9E3779B97F4A7C15u) >> 54); }
static inline struct glyph *at(uint32_t off) { return (struct glyph *)(void *)(cache + off); }

static struct glyph *cache_find(uint64_t key) {
  uint32_t off = *bucket(key);
  while (off && at(off)->key != key) off = at(off)->next;
  return off ? at(off) : NULL;
}
// Room for a glyph with `bytes` of pixels. Too big for the cache: one block the caller frees.
static struct glyph *glyph_new(uint64_t key, size_t bytes, bool *once) {
  size_t need = (sizeof(struct glyph) + bytes + 7) & ~(size_t)7;
  *once = need > CACHE / 8;
  if (*once) return calloc(1, need);
  if (used + need > CACHE) cache_clear();
  struct glyph *g = at(used);
  *g = (struct glyph){.key = key, .next = *bucket(key)};
  *bucket(key) = used;
  used += (uint32_t)need;
  return g;
}

// ---- faces

static void face_close(struct face *f) {
  if (f->hb) hb_font_destroy(f->hb);
  if (f->ft) FT_Done_Face(f->ft);
  if (f->map) munmap(f->map, f->len);
  f->hb = NULL; f->ft = NULL; f->map = NULL; f->size = 0;
}
static void face_forget(struct face *f) {
  face_close(f);
  free(f->path); free(f->vars);
  memset(f, 0, sizeof *f);
}
static bool face_open(struct face *f) {
  if (f->ft) return true;
  if (!f->path || (!ftlib && FT_Init_FreeType(&ftlib))) return false;
  int fd = open(f->path, O_RDONLY | O_CLOEXEC), index = f->index & 0x7fffffff;  // Fontconfig marks variable fonts there
  struct stat st;
  if (fd < 0) return false;
  bool sane = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size < 1 << 30;
  void *m = sane ? mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
  close(fd);
  if (m == MAP_FAILED) return false;
  f->map = m;
  f->len = (size_t)st.st_size;
  hb_blob_t *blob = hb_blob_create(m, (unsigned)f->len, HB_MEMORY_MODE_READONLY, NULL, NULL);
  hb_face_t *face = hb_face_create(blob, (unsigned)index);
  hb_blob_destroy(blob);
  f->hb = hb_font_create(face);  // already at the named instance, if `index` has one
  bool good = hb_face_get_glyph_count(face) && !FT_New_Memory_Face(ftlib, m, (FT_Long)f->len, index, &f->ft);
  hb_face_destroy(face);
  if (!good) {  // also an old bitmap or Type 1 font
    f->ft = NULL;
    face_close(f);
    return false;
  }
  f->colour = FT_HAS_COLOR(f->ft);
  if (!FT_HAS_MULTIPLE_MASTERS(f->ft)) return true;
  if (f->vars) {
    hb_variation_t v[AXES];
    unsigned n = 0;
    for (const char *p = f->vars; *p && n < AXES; p += *p == ',') {
      size_t len = strcspn(p, ",");
      if (hb_variation_from_string(p, (int)len, &v[n])) n++;
      p += len;
    }
    hb_font_set_variations(f->hb, v, n);
  }
  unsigned n = 0;
  const int *c = hb_font_get_var_coords_normalized(f->hb, &n);
  FT_Fixed at16[AXES];
  if (n > AXES) n = AXES;
  for (unsigned i = 0; i < n; i++) at16[i] = (FT_Fixed)c[i] * 4;  // 2.14 to 16.16
  if (n) FT_Set_Var_Blend_Coordinates(f->ft, n, at16);
  return true;
}
static bool face_size(struct face *f, int32_t size) {
  if (f->size == size) return true;
  f->size = 0;
  if (FT_IS_SCALABLE(f->ft)) {
    if (FT_Set_Char_Size(f->ft, size, size, 72, 72)) return false;
  } else {
    // Bitmap emoji: the smallest strike that is big enough, else the biggest.
    int best = -1;
    for (int i = 0; i < f->ft->num_fixed_sizes; i++) {
      FT_Pos p = f->ft->available_sizes[i].y_ppem, b = best < 0 ? 0 : f->ft->available_sizes[best].y_ppem;
      if (best < 0 || (b < size ? p > b : p >= size && p < b)) best = i;
    }
    if (best < 0 || FT_Select_Size(f->ft, best)) return false;
  }
  f->size = size;
  return true;
}

// ---- choosing fonts
//
// Fontconfig leaves about half a megabyte behind in a process even after FcFini, so a forked
// child asks it and sends back only file names. The child lives for about ten milliseconds.

struct answer { int32_t index, bold; char vars[256], path[1000]; };

static void match(FcPattern *p, struct answer *a) {
  FcResult r;
  FcChar8 *s;
  int index = 0;
  FcBool bold = FcFalse;
  FcConfigSubstitute(NULL, p, FcMatchPattern);
  FcDefaultSubstitute(p);
  FcPattern *m = FcFontMatch(NULL, p, &r);
  if (!m || FcPatternGetString(m, FC_FILE, 0, &s) != FcResultMatch || strlen((char *)s) >= sizeof a->path) return;
  strcpy(a->path, (char *)s);
  if (FcPatternGetInteger(m, FC_INDEX, 0, &index) == FcResultMatch) a->index = index;
  if (FcPatternGetBool(m, FC_EMBOLDEN, 0, &bold) == FcResultMatch) a->bold = bold;
  if (FcPatternGetString(m, FC_FONT_VARIATIONS, 0, &s) == FcResultMatch && strlen((char *)s) < sizeof a->vars)
    strcpy(a->vars, (char *)s);
}
static void find_main(const char *name, struct answer *a) {
  static const int weight[MAIN] = {FC_WEIGHT_REGULAR, FC_WEIGHT_MEDIUM, FC_WEIGHT_SEMIBOLD};
  for (int i = 0; i < MAIN; i++) {
    FcPattern *p = FcNameParse((const FcChar8 *)name);
    if (!p && !(p = FcPatternCreate())) return;
    FcPatternDel(p, FC_WEIGHT);
    FcPatternAddInteger(p, FC_WEIGHT, weight[i]);
    FcPatternAddBool(p, FC_SCALABLE, FcTrue);
    match(p, &a[i]);
  }
}
static void find_char(uint32_t c, bool emoji, struct answer *a) {
  FcPattern *p = FcPatternCreate();
  FcCharSet *set = FcCharSetCreate();
  if (!p || !set) return;
  FcCharSetAddChar(set, c);
  FcPatternAddCharSet(p, FC_CHARSET, set);
  FcPatternAddString(p, FC_FAMILY, (const FcChar8 *)(emoji ? "emoji" : "sans-serif"));
  if (emoji) FcPatternAddBool(p, FC_COLOR, FcTrue);
  match(p, a);
}
// Fills `f[0..n]` with the three weights of `name`, or, with no name, one font that has `c`.
static void ask(const char *name, uint32_t c, bool emoji, struct face *f, int n) {
  int end[2];
  struct answer a[MAIN] = {0};
  _Static_assert(sizeof a <= PIPE_BUF, "written and read in one piece");
  if (pipe2(end, O_CLOEXEC)) return;
  pid_t pid = fork();
  if (pid == 0) {
    if (name) find_main(name, a);
    else find_char(c, emoji, a);
    _exit(write(end[1], a, sizeof a) < 0);
  }
  close(end[1]);
  struct pollfd p = {end[0], POLLIN, 0};
  bool told = pid > 0 && poll(&p, 1, 5000) > 0 && read(end[0], a, sizeof a) == sizeof a;  // slow only while Fontconfig rebuilds its cache
  close(end[0]);
  if (pid > 0 && !told) kill(pid, SIGKILL);
  if (pid > 0) waitpid(pid, NULL, 0);
  for (int i = 0; told && i < n; i++) {
    a[i].path[sizeof a->path - 1] = a[i].vars[sizeof a->vars - 1] = 0;
    if (!a[i].path[0]) continue;
    f[i].path = strdup(a[i].path);
    f[i].vars = a[i].vars[0] ? strdup(a[i].vars) : NULL;
    f[i].index = a[i].index;
    f[i].bold = a[i].bold;
  }
}

// Use the font a Fontconfig pattern such as `Noto Sans` names. Returns 1, or 0 with no usable font.
int32_t cae_font(const uint8_t *pattern, size_t n) {
  char name[512];
  if (n >= sizeof name) return 0;
  memcpy(name, pattern, n); name[n] = 0;
  for (int i = 0; i < FACES; i++) face_forget(&faces[i]);
  nfall = 0; lookups = 0;
  memset(missing, 0, sizeof missing);
  cache_clear();
  ask(name, 0, false, faces, MAIN);
  if (!face_open(&faces[0])) {
    for (int i = 0; i < MAIN; i++) face_forget(&faces[i]);
    ask("sans-serif", 0, false, faces, MAIN);
    if (!face_open(&faces[0])) return 0;
  }
  return 1;
}

static bool has(struct face *f, uint32_t c) {
  hb_codepoint_t g;
  return face_open(f) && hb_font_get_nominal_glyph(f->hb, c, &g);
}
// Shown in colour unless the text asks otherwise: Emoji_Presentation in Unicode's emoji-data.txt.
static bool is_emoji(uint32_t c) {
  static const uint16_t r[][2] = {
      {0x231A, 0x231B}, {0x23E9, 0x23EC}, {0x23F0, 0x23F0}, {0x23F3, 0x23F3}, {0x25FD, 0x25FE}, {0x2614, 0x2615},
      {0x2648, 0x2653}, {0x267F, 0x267F}, {0x2693, 0x2693}, {0x26A1, 0x26A1}, {0x26AA, 0x26AB}, {0x26BD, 0x26BE},
      {0x26C4, 0x26C5}, {0x26CE, 0x26CE}, {0x26D4, 0x26D4}, {0x26EA, 0x26EA}, {0x26F2, 0x26F3}, {0x26F5, 0x26F5},
      {0x26FA, 0x26FA}, {0x26FD, 0x26FD}, {0x2705, 0x2705}, {0x270A, 0x270B}, {0x2728, 0x2728}, {0x274C, 0x274C},
      {0x274E, 0x274E}, {0x2753, 0x2755}, {0x2757, 0x2757}, {0x2795, 0x2797}, {0x27B0, 0x27B0}, {0x27BF, 0x27BF},
      {0x2B1B, 0x2B1C}, {0x2B50, 0x2B50}, {0x2B55, 0x2B55}};
  if (c >= 0x1F000 && c < 0x1FB00) return true;
  for (size_t i = 0; i < sizeof r / sizeof *r; i++)
    if (c >= r[i][0] && c <= r[i][1]) return true;
  return false;
}
// The face that has `c`, looking at `first`, then known fallbacks, then the whole system.
static int face_for(uint32_t c, int first, bool emoji) {
  if (!emoji && has(&faces[first], c)) return first;
  for (int i = MAIN; i < MAIN + nfall; i++)
    if (has(&faces[i], c) && (!emoji || faces[i].colour)) return i;
  uint32_t key = c | (uint32_t)emoji << 31, *miss = &missing[(key * 0x9E3779B9u) >> 25];
  if (*miss != key && nfall < FALLBACK && lookups < LOOKUPS) {
    lookups++;
    struct face *f = &faces[MAIN + nfall];
    ask(NULL, c, emoji, f, 1);
    if (has(f, c) && (!emoji || f->colour)) return MAIN + nfall++;
    face_forget(f);
    *miss = key;
  }
  return emoji ? face_for(c, first, false) : first;  // no colour font: plain will do
}

// ---- layout

struct placed { int32_t x, y; uint32_t glyph, cluster; int32_t advance; int face; };
static struct line {
  uint32_t ch[MAX_CHARS], byte[MAX_CHARS];
  uint8_t face[MAX_CHARS];
  hb_script_t script[MAX_CHARS];
  struct placed out[MAX_CHARS * 2];
  int n;
  int32_t width;  // 1/64 px
  bool cut;       // the text was longer than we lay out
} *line;

// One character, never reading past `n`. Bad bytes give U+FFFD, one at a time.
static uint32_t next_char(const uint8_t *s, size_t n, size_t *i) {
  uint32_t c = s[(*i)++];
  if (c < 0x80) return c;
  int more = c >= 0xC2 && c < 0xE0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 0;
  if (!more || n - *i < (size_t)more) return 0xFFFD;
  uint32_t v = c & (0x3Fu >> more);
  for (int k = 0; k < more; k++) {
    uint8_t b = s[*i + (size_t)k];
    if ((b & 0xC0) != 0x80) return 0xFFFD;
    v = v << 6 | (b & 0x3F);
  }
  if ((more == 2 && v < 0x800) || (more == 3 && v < 0x10000) || v > 0x10FFFF || (v >= 0xD800 && v < 0xE000)) return 0xFFFD;
  *i += (size_t)more;
  return v;
}
static bool joins(uint32_t c) {  // stays in the font of the letter before it
  if (c == 0x200C || c == 0x200D || (c >= 0xFE00 && c <= 0xFE0F) || c == 0x20E3 || (c >= 0x1F3FB && c <= 0x1F3FF) ||
      (c >= 0xE0020 && c <= 0xE007F)) return true;
  hb_unicode_general_category_t k = hb_unicode_general_category(hb_unicode_funcs_get_default(), c);
  return k == HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK || k == HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK ||
         k == HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK;
}

static void shape(int from, int to, int32_t size, bool rtl) {
  struct line *l = line;
  struct face *f = &faces[l->face[from]];
  hb_buffer_clear_contents(buf);
  for (int i = from; i < to; i++) hb_buffer_add(buf, l->ch[i], l->byte[i]);
  hb_buffer_set_content_type(buf, HB_BUFFER_CONTENT_TYPE_UNICODE);
  hb_buffer_set_script(buf, l->script[from]);
  hb_buffer_set_direction(buf, rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
  hb_buffer_guess_segment_properties(buf);
  hb_font_set_scale(f->hb, size, size);
  hb_shape(f->hb, buf, NULL, 0);
  unsigned n = 0;
  const hb_glyph_info_t *in = hb_buffer_get_glyph_infos(buf, &n);
  const hb_glyph_position_t *at_ = hb_buffer_get_glyph_positions(buf, &n);
  for (unsigned i = 0; i < n && l->n < MAX_CHARS * 2; i++) {
    l->out[l->n++] = (struct placed){l->width + at_[i].x_offset, at_[i].y_offset, in[i].codepoint, in[i].cluster,
                                     at_[i].x_advance, l->face[from]};
    if (l->width < 1 << 28) l->width += at_[i].x_advance;
  }
}
// The face for this weight, or the regular one. -1: there is nothing to draw with.
static int usable(int32_t face) {
  if (face > 0 && face < MAIN && face_open(&faces[face])) return face;
  return face_open(&faces[0]) ? 0 : -1;
}
// Fills `line`. Returns false when there is no memory for it.
static bool layout(const uint8_t *s, size_t n, int32_t size, int face) {
  if (!line && !(line = malloc(sizeof *line))) return false;
  if (!buf) buf = hb_buffer_create();
  struct line *l = line;
  l->n = 0;
  l->width = 0;
  l->cut = false;
  if (nfall == FALLBACK) {  // full: start over, so this line can find what it needs
    for (int i = MAIN; i < FACES; i++) face_forget(&faces[i]);
    nfall = 0;
    cache_clear();
  }
  int count = 0;
  size_t i = 0;
  while (i < n) {
    if (count == MAX_CHARS || i >= MAX_BYTES) { l->cut = true; break; }
    l->byte[count] = (uint32_t)i;
    uint32_t c = next_char(s, n, &i);
    if (c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0x2028 || c == 0x2029) c = ' ';
    l->ch[count++] = c;
  }
  hb_unicode_funcs_t *u = hb_unicode_funcs_get_default();
  hb_script_t script = HB_SCRIPT_COMMON;
  for (int k = 0; k < count; k++) {
    uint32_t c = l->ch[k], after = k + 1 < count ? l->ch[k + 1] : 0;
    if (k && (joins(c) || l->ch[k - 1] == 0x200D)) l->face[k] = l->face[k - 1];
    else if (c == ' ' && k && !faces[l->face[k - 1]].colour) l->face[k] = l->face[k - 1];
    else l->face[k] = (uint8_t)face_for(c, face, after != 0xFE0E && c > ' ' && (after == 0xFE0F || is_emoji(c)));
    hb_script_t sc = hb_unicode_script(u, c);
    if (sc != HB_SCRIPT_COMMON && sc != HB_SCRIPT_INHERITED && sc != HB_SCRIPT_UNKNOWN) script = sc;
    l->script[k] = script;
  }
  for (int k = count - 2; k >= 0; k--)  // leading digits and signs take the script that follows
    if (l->script[k] == HB_SCRIPT_COMMON) l->script[k] = l->script[k + 1];
  for (int a = 0; a < count;) {
    int b = a + 1;
    while (b < count && l->face[b] == l->face[a] && l->script[b] == l->script[a]) b++;
    shape(a, b, size, hb_script_get_horizontal_direction(l->script[a]) == HB_DIRECTION_RTL);
    a = b;
  }
  return true;
}

// ---- drawing

// Blending happens in sRGB, which thins light text on dark. Lift its middle greys a little:
// a + 0.35 a (1 - a). Dark text on light already looks heavy enough.
static inline uint8_t lift(uint32_t a) { return (uint8_t)(a + a * (255 - a) * 89 / 65025); }

// Averages the source pixels under each target pixel. Premultiplied, so plain sums are right.
static void shrink(const uint8_t *src, int sw, int sh, int pitch, uint32_t *dst, int dw, int dh) {
  for (int y = 0; y < dh; y++) {
    float y0 = (float)y * (float)sh / (float)dh, y1 = (float)(y + 1) * (float)sh / (float)dh;
    for (int x = 0; x < dw; x++) {
      float x0 = (float)x * (float)sw / (float)dw, x1 = (float)(x + 1) * (float)sw / (float)dw;
      float sum[4] = {0}, all = 0;
      for (int j = (int)y0; j < sh && (float)j < y1; j++) {
        float wy = ((float)(j + 1) < y1 ? (float)(j + 1) : y1) - ((float)j > y0 ? (float)j : y0);
        for (int i = (int)x0; i < sw && (float)i < x1; i++) {
          float w = wy * (((float)(i + 1) < x1 ? (float)(i + 1) : x1) - ((float)i > x0 ? (float)i : x0));
          const uint8_t *p = src + j * pitch + i * 4;
          for (int k = 0; k < 4; k++) sum[k] += w * (float)p[k];
          all += w;
        }
      }
      uint32_t out = 0;
      for (int k = 0; k < 4 && all > 0; k++) out |= (uint32_t)(sum[k] / all + 0.5f) << (8 * k);
      dst[y * dw + x] = out;
    }
  }
}

static struct glyph *glyph_get(int face, uint32_t id, int32_t size, uint32_t sub, bool light, bool *once) {
  struct face *f = &faces[face];
  *once = false;
  if (f->colour) { sub = 0; light = false; }
  uint64_t key = (uint64_t)id << 32 | (uint64_t)(uint32_t)size << 8 | (uint32_t)face << 3 | sub << 1 | light;
  struct glyph *g = cache_find(key);
  if (g) return g;
  if (!face_open(f) || !face_size(f, size)) return NULL;
  int flags = f->colour ? FT_LOAD_COLOR : FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING;
  if (FT_Load_Glyph(f->ft, id, flags)) return NULL;
  FT_GlyphSlot s = f->ft->glyph;
  if (s->format == FT_GLYPH_FORMAT_OUTLINE) {
    if (f->bold) FT_Outline_EmboldenXY(&s->outline, size / 24, 0);
    if (sub) FT_Outline_Translate(&s->outline, (FT_Pos)sub * 16, 0);
  }
  if (s->format != FT_GLYPH_FORMAT_BITMAP && FT_Render_Glyph(s, FT_RENDER_MODE_NORMAL)) return NULL;
  const FT_Bitmap *b = &s->bitmap;
  if (b->width > 4096 || b->rows > 4096) return NULL;
  int w = (int)b->width, h = (int)b->rows;
  if (b->pixel_mode == FT_PIXEL_MODE_BGRA) {
    float k = FT_IS_SCALABLE(f->ft) ? 1 : (float)size / (float)f->ft->size->metrics.y_ppem / 64;
    int dw = (int)((float)w * k + 0.5f), dh = (int)((float)h * k + 0.5f);
    if (w && h && !dw) dw = 1;
    if (w && h && !dh) dh = 1;
    if (dw > 1024 || dh > 1024 || !(g = glyph_new(key, (size_t)dw * (size_t)dh * 4, once))) return NULL;
    g->w = (uint16_t)dw; g->h = (uint16_t)dh; g->colour = 1;
    g->left = (int16_t)((float)s->bitmap_left * k + (s->bitmap_left < 0 ? -0.5f : 0.5f));
    g->top = (int16_t)((float)s->bitmap_top * k + 0.5f);
    shrink(b->buffer, w, h, b->pitch, (uint32_t *)(void *)(g + 1), dw, dh);
    return g;
  }
  if (b->pixel_mode != FT_PIXEL_MODE_GRAY) w = h = 0;
  if (!(g = glyph_new(key, (size_t)w * (size_t)h, once))) return NULL;
  g->w = (uint16_t)w; g->h = (uint16_t)h; g->left = (int16_t)s->bitmap_left; g->top = (int16_t)s->bitmap_top;
  uint8_t *d = (uint8_t *)(g + 1);
  for (int j = 0; j < h; j++) {
    const uint8_t *r = b->buffer + j * b->pitch;
    for (int i = 0; i < w; i++) *d++ = light ? lift(r[i]) : r[i];
  }
  return g;
}
static void draw(int32_t x, int32_t y, const struct placed *p, int32_t size, uint32_t color) {
  uint32_t r = color >> 16 & 255, gr = color >> 8 & 255, b = color & 255;
  bool light = r * 54 + gr * 183 + b * 19 > 110 * 256, once;
  int32_t px = x * 64 + p->x + (faces[p->face].colour ? 32 : 8), sub = px >> 4 & 3;
  struct glyph *g = glyph_get(p->face, p->glyph, size, (uint32_t)sub, light, &once);
  if (!g) return;
  int32_t gx = (px >> 6) + g->left, gy = y - ((p->y + 32) >> 6) - g->top;
  if (g->colour) blit_argb(gx, gy, g->w, g->h, g->w, (const uint32_t *)(const void *)(g + 1));
  else blit_mask(gx, gy, g->w, g->h, g->w, (const uint8_t *)(g + 1), color);
  if (once) free(g);
}

static int32_t sane(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

void text_draw(const struct op *o, const uint8_t *s) {
  int32_t size = sane(o->a, 64, 256 * 64), face = usable(o->b);
  int32_t x = sane(o->x, -100000, 100000), y = sane(o->y, -100000, 100000), room = sane(o->w, 0, 100000) * 64;
  if (face < 0 || !cache_open() || !layout(s, o->len, size, face)) return;
  struct line *l = line;
  int n = l->n;
  bool cut = room && (l->width > room || l->cut);
  hb_codepoint_t dots = 0;
  int32_t wide = 0, end = l->width;
  int copies = 1;
  if (cut) {
    hb_font_t *h = faces[face].hb;
    hb_font_set_scale(h, size, size);
    if (!hb_font_get_nominal_glyph(h, 0x2026, &dots) && hb_font_get_nominal_glyph(h, '.', &dots)) copies = 3;
    wide = dots ? hb_font_get_glyph_h_advance(h, dots) : 0;
    // Drop whole clusters from the end until the dots fit, then any space before them.
    while (n > 0 && (end + wide * copies > room || (n < l->n && l->out[n].cluster == l->out[n - 1].cluster) ||
                     (l->out[n - 1].cluster < o->len && s[l->out[n - 1].cluster] <= ' ')))
      end -= l->out[--n].advance;
  }
  for (int i = 0; i < n; i++) {
    const struct placed *p = &l->out[i];
    if (x + (p->x >> 6) > cv.x1 + size / 32) continue;
    draw(x, y, p, size, p->cluster < 64 && o->mask >> p->cluster & 1 ? o->color2 : o->color);
  }
  for (int i = 0; cut && dots && i < copies && end + wide <= room; i++, end += wide)
    draw(x, y, &(struct placed){end, 0, dots, 0, wide, face}, size, o->color);
}

// Width in pixels, rounded up; at least this much `w` draws without an ellipsis. Counts the
// first 1024 characters.
int32_t cae_measure(const uint8_t *s, size_t n, int32_t size64, int32_t face) {
  int f = usable(face);
  if (!n || f < 0 || !layout(s, n, sane(size64, 64, 256 * 64), f)) return 0;
  return line->width <= 0 ? 0 : (line->width + 63) >> 6;
}

// For when the panel hides. Keeps only which files to use, so showing again needs no Fontconfig.
void cae_text_trim(void) {
  for (int i = 0; i < FACES; i++) face_close(&faces[i]);
  if (ftlib) FT_Done_FreeType(ftlib);
  if (buf) hb_buffer_destroy(buf);
  if (cache) munmap(cache, CACHE);
  free(line);
  ftlib = NULL; buf = NULL; cache = NULL; line = NULL;
  used = 0; lookups = 0;
  malloc_trim(0);
}

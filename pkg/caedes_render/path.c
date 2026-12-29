// Line icons and filled marks from a tiny path language, in a 24 by 24 box:
// M x y, L x y, C x1 y1 x2 y2 x y, Z, and O cx cy r for a circle. Strokes have round ends.
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include "raster.h"

enum { MAX_SEG = 256 };
struct seg { float x0, y0, x1, y1; };
struct shape { struct seg s[MAX_SEG]; int n; float k; };

static void line(struct shape *p, float x0, float y0, float x1, float y1) {
  if (p->n < MAX_SEG) p->s[p->n++] = (struct seg){x0 * p->k, y0 * p->k, x1 * p->k, y1 * p->k};
}
static void curve(struct shape *p, const float *v, float x0, float y0) {
  float px = x0, py = y0;
  for (int i = 1; i <= 10; i++) {
    float t = (float)i / 10, u = 1 - t, a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
    float x = a * x0 + b * v[0] + c * v[2] + d * v[4], y = a * y0 + b * v[1] + c * v[3] + d * v[5];
    line(p, px, py, x, y);
    px = x; py = y;
  }
}
static void parse(struct shape *p, const char *s, size_t n) {
  float x = 0, y = 0, sx = 0, sy = 0, v[6];
  size_t i = 0;
  while (i < n) {
    char c = s[i++];
    int want = c == 'M' || c == 'L' ? 2 : c == 'C' ? 6 : c == 'O' ? 3 : 0;
    for (int k = 0; k < want; k++) {
      while (i < n && (s[i] == ' ' || s[i] == ',')) i++;
      float sign = 1, num = 0, unit = 1;
      if (i < n && s[i] == '-') { sign = -1; i++; }
      while (i < n && s[i] >= '0' && s[i] <= '9') num = num * 10 + (float)(s[i++] - '0');
      if (i < n && s[i] == '.') for (i++; i < n && s[i] >= '0' && s[i] <= '9'; i++) num += (float)(s[i] - '0') * (unit /= 10);
      v[k] = sign * num;
    }
    if (c == 'M') { x = sx = v[0]; y = sy = v[1]; }
    else if (c == 'L') { line(p, x, y, v[0], v[1]); x = v[0]; y = v[1]; }
    else if (c == 'C') { curve(p, v, x, y); x = v[4]; y = v[5]; }
    else if (c == 'Z') { line(p, x, y, sx, sy); x = sx; y = sy; }
    else if (c == 'O')
      for (int k = 0; k < 24; k++) {
        float a = (float)k * 0.2617994f, b = (float)(k + 1) * 0.2617994f;
        line(p, v[0] + v[2] * cosf(a), v[1] + v[2] * sinf(a), v[0] + v[2] * cosf(b), v[1] + v[2] * sinf(b));
      }
  }
}

static float distance(const struct shape *p, float x, float y) {
  float best = 1e9f;
  for (int i = 0; i < p->n; i++) {
    const struct seg *s = &p->s[i];
    float dx = s->x1 - s->x0, dy = s->y1 - s->y0, len = dx * dx + dy * dy;
    float t = len > 0 ? ((x - s->x0) * dx + (y - s->y0) * dy) / len : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    float ex = x - s->x0 - t * dx, ey = y - s->y0 - t * dy, d = ex * ex + ey * ey;
    if (d < best) best = d;
  }
  return __builtin_elementwise_sqrt(best);
}
static bool inside(const struct shape *p, float x, float y) {
  bool in = false;
  for (int i = 0; i < p->n; i++) {
    const struct seg *s = &p->s[i];
    if ((s->y0 > y) != (s->y1 > y) && x < s->x0 + (y - s->y0) * (s->x1 - s->x0) / (s->y1 - s->y0)) in = !in;
  }
  return in;
}

void path_draw(const struct op *o, const char *s) {
  if (o->w <= 0 || o->w > 512) return;
  struct shape p = {.n = 0, .k = (float)o->w / 24.0f};
  parse(&p, s, o->len);
  float half = (float)o->b / 128.0f;
  for (int32_t j = -1; j <= o->w; j++) {
    if (o->y + j < cv.y0 || o->y + j >= cv.y1) continue;
    for (int32_t i = -1; i <= o->w; i++) {
      float x = (float)i + 0.5f, y = (float)j + 0.5f, d = distance(&p, x, y);
      float c = o->b > 0 ? half + 0.5f - d : 0.5f + (inside(&p, x, y) ? d : -d);
      if (c <= 0) continue;
      uint8_t a = c >= 1 ? 255 : (uint8_t)(c * 255);
      blit_mask(o->x + i, o->y + j, 1, 1, 1, &a, o->color);
    }
  }
}

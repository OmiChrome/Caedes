#pragma once
#include <stddef.h>
#include <stdint.h>

// Keep in step with `cae.OP_*` and `cae.Op` in pkg/caedes_core/frame.blood.
enum { OP_FILL = 1, OP_STROKE, OP_TEXT, OP_PATH, OP_IMAGE, OP_CLIP, OP_SHINE, OP_POOL };
struct op {
  uint32_t kind;
  int32_t x, y, w, h, a, b;
  uint32_t color, color2, len;
  uint64_t from, mask;
};

// Where drawing goes. Nothing outside x0..x1, y0..y1 is touched.
struct canvas { uint32_t *px; int32_t w, h, x0, y0, x1, y1; };
extern struct canvas cv;

void blit_mask(int32_t x, int32_t y, int32_t w, int32_t h, int32_t pitch, const uint8_t *m, uint32_t color);
void blit_argb(int32_t x, int32_t y, int32_t w, int32_t h, int32_t stride, const uint32_t *s);
void text_draw(const struct op *o, const uint8_t *s);
void path_draw(const struct op *o, const char *s);

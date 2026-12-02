/* Subway Surfers: the fonts (assets.c, made by tools/assets.py). */
#ifndef SS_ASSETS_H
#define SS_ASSETS_H
#include <stdint.h>

typedef struct {
  uint8_t w, h;
  int8_t x, y;      /* the top-left pixel from the pen (y from the baseline) */
  uint8_t advance;
  uint16_t offset;  /* into data: 2-bit coverage (0..3), four pixels a byte from the low bits, row by row */
} __attribute__((packed)) Glyph;   /* (7 bytes, not 8) */

typedef struct {
  uint8_t first, count, ascent, descent;
  const Glyph *glyphs;
  const uint8_t *data;        /* (their outlines are grown from them as they are drawn: draw.c) */
} Font;

extern const Font font_big, font_mid, font_small;

#endif

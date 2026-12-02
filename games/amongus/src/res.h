/* Among Us: the pictures, fonts and the ship's floor in data.bin (tools/shrink.py). */
#ifndef AU_RES_H
#define AU_RES_H
#include <stdbool.h>
#include <stdint.h>
#include "data.h"
#include "plat.h"

extern const uint8_t au_data[];

/* a picture: its colours (RGB565, then alpha 0-255), then 8, 4 (P_4BIT) or 2 (P_2BIT) bits a pixel, high bits
 * first, rows of whole bytes. Each stored pixel is scale x scale on the screen: w, h and the pivot are on the screen.
 * P_MIX pictures (the players) have no colours of their own: their pixels index a mix table, coloured per player. */
typedef struct {
  uint16_t w, h;
  int16_t ox, oy;        /* its pivot, from the top-left */
  uint8_t ncolors, flags;
  uint8_t scale, pad;
} Pic;
enum { P_4BIT = 1, P_OPAQUE = 2, P_MIX = 4, P_2BIT = 8 };

/* a picture (NULL if none). Most are stored as they are; the ones of a screen (the tasks' panels, the meeting...)
 * are packed together and unpacked into RAM by the first pic() that needs them, kept until another bank is needed:
 * a screen draws from one bank only */
const Pic *pic(int id);
/* a packed picture unpacked into its own slot (1 or 2: the kill's two players), kept until another needs it */
const Pic *pic_in(int id, int slot);
const void *blob(int id);
/* RAM for something else for a moment (the saves): what was unpacked there is unpacked again when needed */
uint8_t *scratch_borrow(uint32_t *size);

static inline int pic_bpp(const Pic *p) { return p->flags & P_2BIT ? 2 : p->flags & P_4BIT ? 4 : 8; }
static inline int pic_stride(const Pic *p) { return ((p->w / p->scale) * pic_bpp(p) + 7) >> 3; }
static inline int pic_ncolors(const Pic *p) { return p->ncolors ? p->ncolors : 256; }
static inline const uint16_t *pic_pal(const Pic *p) { return (const uint16_t *)(const void *)(p + 1); }
static inline const uint8_t *pic_alpha(const Pic *p) { return (const uint8_t *)(pic_pal(p) + pic_ncolors(p)); }
static inline const uint8_t *pic_px(const Pic *p) {
  if (p->flags & P_MIX) return (const uint8_t *)(p + 1);
  int n = pic_ncolors(p);
  uintptr_t a = (uintptr_t)((const uint8_t *)(pic_pal(p) + n) + n);
  return (const uint8_t *)((a + 3) & ~(uintptr_t)3);
}
/* the stored pixel x of a row */
static inline unsigned px_get(const uint8_t *row, int x, int bpp) {
  if (bpp == 8) return row[x];
  if (bpp == 4) return x & 1 ? row[x >> 1] & 15 : row[x >> 1] >> 4;
  return (unsigned)(row[x >> 2] >> (6 - 2 * (x & 3))) & 3;
}
/* the colour index at (x, y) on the screen from the picture's top-left (inside it) */
static inline unsigned pic_index(const Pic *p, const uint8_t *px, int x, int y) {
  int s = p->scale;
  if (s == 2) x >>= 1, y >>= 1;
  else if (s != 1) x /= s, y /= s;
  return px_get(px + y * pic_stride(p), x, pic_bpp(p));
}
/* the colour at (x, y) from the top-left, or -1 if clear */
static inline int pic_rgb(const Pic *p, int x, int y) {
  if ((unsigned)x >= p->w || (unsigned)y >= p->h) return -1;
  unsigned i = pic_index(p, pic_px(p), x, y);
  if (pic_alpha(p)[i] < 128) return -1;
  return pic_pal(p)[i];
}

typedef struct {
  uint8_t w, h;
  int8_t x, y;             /* from the pen; y from the baseline */
  uint8_t adv, pad;
  uint16_t off;            /* 2-bit coverage, four pixels a byte */
} Glyph;
typedef struct {
  uint8_t first, count, height, ascent;
} Font;
/* what the game draws all the time (the players, doors, vents, fonts, masks), unpacked into RAM once: off in it */
const uint8_t *core(uint32_t off);
/* (FONT_HUGE is the big one drawn 2x) */
static inline const Font *font(int id) {
  static const uint16_t AT[] = {CORE_FONT};
  return (const Font *)(const void *)core(AT[id > FONT_BIG ? FONT_BIG : id]);
}
static inline const Glyph *font_glyphs(const Font *f) { return (const Glyph *)(const void *)(f + 1); }
static inline const uint8_t *font_bits(const Font *f) { return (const uint8_t *)(font_glyphs(f) + f->count); }

/* ---- the ship's floor: texels of SHIP_S x SHIP_S ship pixels, 64 colours (0: space), blocks of SHIP_BLOCK x
 * SHIP_BLOCK texels packed, the ones around the camera unpacked in a cache ---- */
typedef struct {
  uint16_t tw, th, bw, bh;   /* texels, blocks */
  uint16_t pal[SHIP_COLORS];
} ShipHead;
static inline const ShipHead *ship_head(void) { return (const ShipHead *)blob(BLOB_SHIP); }
/* the most blocks the screen can show at once, across and down */
#define SHIP_VCOLS ((SCREEN_W / SHIP_S + SHIP_BLOCK - 1) / SHIP_BLOCK + 1)
#define SHIP_VROWS ((SCREEN_H / SHIP_S + SHIP_BLOCK - 1) / SHIP_BLOCK + 1)
typedef struct {
  int bx0, by0;               /* the first block (may be outside the ship) */
  const uint8_t *blk[SHIP_VROWS][SHIP_VCOLS];   /* NULL: nothing there (space) */
} ShipView;
extern ShipView ship_view;
/* the blocks under the screen with (cx, cy) the ship pixel at its top-left, unpacked if they are not already */
void ship_prepare(int cx, int cy);
static inline int fdiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
/* the colour index of texel (tx, ty) among the ones ship_prepare made ready (0: space) */
static inline unsigned ship_texel(int tx, int ty) {
  int bx = fdiv(tx, SHIP_BLOCK) - ship_view.bx0, by = fdiv(ty, SHIP_BLOCK) - ship_view.by0;
  if ((unsigned)bx >= SHIP_VCOLS || (unsigned)by >= SHIP_VROWS) return 0;
  const uint8_t *b = ship_view.blk[by][bx];
  if (!b) return 0;
  return b[(ty & (SHIP_BLOCK - 1)) * SHIP_BLOCK + (tx & (SHIP_BLOCK - 1))];
}
/* block (bx, by) unpacked in a corner of the cache ship_prepare doesn't use while the cameras show (NULL: space) */
const uint8_t *ship_block_tmp(int bx, int by);
/* the cameras' views (CAMS_SW x CAMS_H colour indices each), in RAM over the ship's cache (the ship isn't drawn behind
 * them); *ready: still there from the last time (else they are to be made again) */
uint8_t *ship_cams(bool *ready);
#define CAMS_W 88
#define CAMS_H 42
#define CAMS_SW (CAMS_W / 2)   /* (stored at half width: each sample 2 pixels wide) */
/* (tests) how many times a frame unpacked the screen's bank */
extern int res_bank_loads;
#endif

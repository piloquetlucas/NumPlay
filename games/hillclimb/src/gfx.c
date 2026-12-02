/* Drawing (gfx.h): the frame's commands, then each band of rows painted with every command that reaches it. */
#include <math.h>
#include <string.h>
#include "gfx.h"

enum { C_FILL, C_RRECT, C_VGRAD, C_ROWS, C_IMAGE, C_BLIT, C_TEXT, C_CIRCLE, C_RING, C_TUBE, C_GROUND, C_LIQUID };

typedef struct {
  uint8_t type, alpha;
  int16_t x0, y0, x1, y1;          /* the pixels it may touch: [x0, x1) x [y0, y1) */
  union {
    struct { uint16_t c; } fill;
    struct { float x, y, w, h; uint16_t c; int16_t r; } rr;
    struct { uint32_t top, bottom; int16_t y, h; } grad;
    struct { const uint16_t (*rows)[4]; int16_t y; } rows;
    struct { const Img *im; int32_t ua, ub, va, vb, u0, v0; } image;   /* u = u0 + ua x + ub y (16.16) */
    struct { const Img *im; int16_t x, y; uint8_t zs; } blit;            /* its top-left; log2 of its zoom */
    struct { const char *s; uint8_t font; uint16_t c, oc; int16_t x, y; } text;
    struct { float x, y, r, t; uint16_t c; } circle;
    struct { float ax, ay, bx, by, r; uint16_t c; } tube;
  };
} Cmd;

static Cmd cmds[GFX_MAX_CMDS];
static int ncmds;
static char pool[GFX_TEXT_POOL];
static int npool;
static uint16_t *band;
static int by0, by1;   /* the band being painted */
Ground gfx_ground;

void gfx_init(uint16_t *b) { band = b; }
void gfx_begin(void) { ncmds = npool = 0; }

static Cmd *add(int type, int x0, int y0, int x1, int y1, int alpha) {
  if (ncmds >= GFX_MAX_CMDS || alpha <= 0) return NULL;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > SCREEN_W) x1 = SCREEN_W;
  if (y1 > SCREEN_H) y1 = SCREEN_H;
  if (x0 >= x1 || y0 >= y1) return NULL;
  Cmd *c = &cmds[ncmds++];
  c->type = (uint8_t)type, c->alpha = (uint8_t)(alpha > 255 ? 255 : alpha);
  c->x0 = (int16_t)x0, c->y0 = (int16_t)y0, c->x1 = (int16_t)x1, c->y1 = (int16_t)y1;
  return c;
}

/* ------------------------------------------------------------------ pixels */
static inline uint16_t pack(uint32_t r, uint32_t g, uint32_t b) {
  return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
}
/* premultiplied (r, g, b) with coverage a (0-255) over the pixel */
static inline void over(uint16_t *p, uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
  if (a >= 252) {
    *p = pack(r, g, b);
    return;
  }
  uint32_t d = *p, k = 256 - a;
  uint32_t dr = (d >> 11) << 3 | d >> 13, dg = ((d >> 5) & 63) << 2 | ((d >> 9) & 3), db = (d & 31) << 3 | ((d >> 2) & 7);
  r += dr * k >> 8, g += dg * k >> 8, b += db * k >> 8;
  *p = pack(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
}
/* colour c at coverage a (0-255) over the pixel */
static inline void blend(uint16_t *p, uint16_t c, uint32_t a) {
  if (a >= 252) {
    *p = c;
    return;
  }
  uint32_t x = (c | (uint32_t)c << 16) & 0x07E0F81Fu, y = (*p | (uint32_t)*p << 16) & 0x07E0F81Fu;
  y = (y + ((x - y) * (a >> 3) >> 5)) & 0x07E0F81Fu;
  *p = (uint16_t)(y | y >> 16);
}

/* ------------------------------------------------------------------ commands */
void gfx_fill(int x, int y, int w, int h, uint16_t c, int alpha) {
  Cmd *k = add(C_FILL, x, y, x + w, y + h, alpha);
  if (k) k->fill.c = c;
}

void gfx_rrect(int x, int y, int w, int h, int r, uint16_t c, int alpha) {
  Cmd *k = add(C_RRECT, x, y, x + w, y + h, alpha);
  if (!k) return;
  /* (the corners are measured from the rectangle itself, not its clipped part) */
  k->rr.x = (float)x, k->rr.y = (float)y, k->rr.w = (float)w, k->rr.h = (float)h, k->rr.c = c, k->rr.r = (int16_t)r;
}

void gfx_vgrad(int x, int y, int w, int h, uint32_t top, uint32_t bottom) {
  Cmd *k = add(C_VGRAD, x, y, x + w, y + h, 255);
  if (!k) return;
  k->grad.top = top, k->grad.bottom = bottom, k->grad.y = (int16_t)y, k->grad.h = (int16_t)h;
}

void gfx_dither(uint32_t r, uint32_t g, uint32_t b, int y, uint16_t out[4]) {
  static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  /* (each channel in its steps, 31 or 63, and 4 bits under them) */
  uint32_t r5 = r * 31 / 255 >> 4, g6 = g * 63 / 255 >> 4, b5 = b * 31 / 255 >> 4;
  for (int x = 0; x < 4; x++) {
    uint32_t t = bayer[y & 3][x];
    uint32_t rr = (r5 >> 4) + ((r5 & 15) > t), gg = (g6 >> 4) + ((g6 & 15) > t), bb = (b5 >> 4) + ((b5 & 15) > t);
    out[x] = (uint16_t)((rr > 31 ? 31 : rr) << 11 | (gg > 63 ? 63 : gg) << 5 | (bb > 31 ? 31 : bb));
  }
}

void gfx_rows(const uint16_t (*rows)[4], int x0, int y0, int x1, int y1) {
  Cmd *k = add(C_ROWS, x0, y0, x1, y1, 255);
  if (k) k->rows.rows = rows, k->rows.y = (int16_t)y0;
}

static void corners(float x, float y, float scale, float ca, float sa, float u, float v, float *sx, float *sy) {
  *sx = x + scale * (ca * u + sa * v);
  *sy = y + scale * (-sa * u + ca * v);
}

void gfx_image_point(int id, float x, float y, float scale, float angle, float u, float v, float *sx, float *sy) {
  const Img *im = img(id);
  corners(x, y, scale * im->zoom, cosf(angle), sinf(angle), u - im->px4 / 4.0f, v - im->py4 / 4.0f, sx, sy);
}

/* a picture at its own size, its top-left on a pixel: copied, not filtered */
static void blit(const Img *im, int x, int y, int zs, int alpha) {
  Cmd *k = add(C_BLIT, x, y, x + (im->w << zs), y + (im->h << zs), alpha);
  if (k) k->blit.im = im, k->blit.x = (int16_t)x, k->blit.y = (int16_t)y, k->blit.zs = (uint8_t)zs;
}

void gfx_image_px(int id, float x, float y, int alpha) {
  const Img *im = img(id);
  int zs = im->zoom == 2 ? 1 : im->zoom == 4 ? 2 : im->zoom == 8 ? 3 : 0;
  if (im->flags & IMG_TILED || 1 << zs != im->zoom) {   /* (tiled ones: only at their size) */
    gfx_image(id, x, y, 1, 0, alpha);
    return;
  }
  blit(im, (int)floorf(x - (float)(im->px4 << zs) / 4.0f + 0.5f), (int)floorf(y - (float)(im->py4 << zs) / 4.0f + 0.5f), zs,
       alpha);
}

void gfx_image(int id, float x, float y, float scale, float angle, int alpha) {
  const Img *im = img(id);
  scale *= im->zoom;   /* (a picture of the menus kept smaller) */
  if (scale <= 0.01f) return;
  /* (a wheel's angle grows with the distance, and sinf and cosf get slow past 200 or so) */
  if (angle > 6.2831853f || angle < -6.2831853f) angle = fmodf(angle, 6.2831853f);
  if (angle == 0 && scale > 0.999f && scale < 1.001f) {
    blit(im, (int)floorf(x - im->px4 / 4.0f + 0.5f), (int)floorf(y - im->py4 / 4.0f + 0.5f), 0, alpha);
    return;
  }
  float ca = cosf(angle), sa = sinf(angle), px = im->px4 / 4.0f, py = im->py4 / 4.0f;
  float xs[4], ys[4];
  corners(x, y, scale, ca, sa, -px, -py, &xs[0], &ys[0]);
  corners(x, y, scale, ca, sa, im->w - px, -py, &xs[1], &ys[1]);
  corners(x, y, scale, ca, sa, -px, im->h - py, &xs[2], &ys[2]);
  corners(x, y, scale, ca, sa, im->w - px, im->h - py, &xs[3], &ys[3]);
  float mx0 = xs[0], mx1 = xs[0], my0 = ys[0], my1 = ys[0];
  for (int i = 1; i < 4; i++) {
    if (xs[i] < mx0) mx0 = xs[i];
    if (xs[i] > mx1) mx1 = xs[i];
    if (ys[i] < my0) my0 = ys[i];
    if (ys[i] > my1) my1 = ys[i];
  }
  if (mx1 < 0 || my1 < 0 || mx0 > SCREEN_W || my0 > SCREEN_H) return;
  Cmd *k = add(C_IMAGE, (int)floorf(mx0) - 1, (int)floorf(my0) - 1, (int)ceilf(mx1) + 1, (int)ceilf(my1) + 1, alpha);
  if (!k) return;
  float is = 1.0f / scale;
  float ua = ca * is, ub = -sa * is, va = sa * is, vb = ca * is;
  /* the texel coordinates of pixel (0, 0)'s centre, half a texel back for the filter */
  float u0 = px - 0.5f + ua * (0.5f - x) + ub * (0.5f - y);
  float v0 = py - 0.5f + va * (0.5f - x) + vb * (0.5f - y);
  k->image.im = im;
  k->image.ua = (int32_t)(ua * 65536), k->image.ub = (int32_t)(ub * 65536);
  k->image.va = (int32_t)(va * 65536), k->image.vb = (int32_t)(vb * 65536);
  k->image.u0 = (int32_t)(u0 * 65536), k->image.v0 = (int32_t)(v0 * 65536);
}

void gfx_image_box(int id, int x, int y, int w, int h, int alpha) {
  const Img *im = img(id);
  if (w <= 0 || h <= 0) return;
  if (w == im->w && h == im->h) {
    blit(im, x, y, 0, alpha);
    return;
  }
  Cmd *k = add(C_IMAGE, x, y, x + w, y + h, alpha);
  if (!k) return;
  float sx = (float)im->w / w, sy = (float)im->h / h;
  k->image.im = im;
  k->image.ua = (int32_t)(sx * 65536), k->image.ub = 0, k->image.va = 0, k->image.vb = (int32_t)(sy * 65536);
  k->image.u0 = (int32_t)((sx * (0.5f - x) - 0.5f) * 65536);
  k->image.v0 = (int32_t)((sy * (0.5f - y) - 0.5f) * 65536);
}

int gfx_text_width(int fid, const char *s) {
  const Font *f = font(fid);
  const Glyph *g = font_glyphs(f);
  int w = 0;
  for (; *s; s++) {
    int c = (uint8_t)*s - f->first;
    if (c >= 0 && c < f->count) w += g[c].adv;
  }
  return w * font_scale(fid);
}

int gfx_text(int fid, int x, int y, const char *s, uint16_t color, uint16_t outline, int align) {
  const Font *f = font(fid);
  int n = (int)strlen(s), w = gfx_text_width(fid, s);
  if (align == 1) x -= w / 2;
  else if (align == 2) x -= w;
  if (npool + n + 1 > GFX_TEXT_POOL) return w;
  int sc = font_scale(fid);
  Cmd *k = add(C_TEXT, x - 4, y - f->ascent * sc - 4, x + w + 6, y + (f->height - f->ascent) * sc + 4, 255);
  if (!k) return w;
  memcpy(pool + npool, s, (size_t)n + 1);
  k->text.s = pool + npool;
  npool += n + 1;
  k->text.font = (uint8_t)fid, k->text.c = color, k->text.oc = outline, k->text.x = (int16_t)x, k->text.y = (int16_t)y;
  return w;
}

void gfx_circle(float x, float y, float r, uint16_t c, int alpha) {
  Cmd *k = add(C_CIRCLE, (int)(x - r) - 1, (int)(y - r) - 1, (int)(x + r) + 2, (int)(y + r) + 2, alpha);
  if (k) k->circle.x = x, k->circle.y = y, k->circle.r = r, k->circle.c = c;
}

void gfx_ring(float x, float y, float r, float t, uint16_t c, int alpha) {
  Cmd *k = add(C_RING, (int)(x - r) - 1, (int)(y - r) - 1, (int)(x + r) + 2, (int)(y + r) + 2, alpha);
  if (k) k->circle.x = x, k->circle.y = y, k->circle.r = r, k->circle.t = t, k->circle.c = c;
}

void gfx_tube(float x0, float y0, float x1, float y1, float r, uint16_t c, int alpha) {
  float lx = x0 < x1 ? x0 : x1, hx = x0 < x1 ? x1 : x0, ly = y0 < y1 ? y0 : y1, hy = y0 < y1 ? y1 : y0;
  Cmd *k = add(C_TUBE, (int)(lx - r) - 1, (int)(ly - r) - 1, (int)(hx + r) + 2, (int)(hy + r) + 2, alpha);
  if (k) k->tube.ax = x0, k->tube.ay = y0, k->tube.bx = x1, k->tube.by = y1, k->tube.r = r, k->tube.c = c;
}

void gfx_ground_draw(void) { add(C_GROUND, 0, 0, SCREEN_W, SCREEN_H, 255); }
void gfx_liquid_draw(void) { add(C_LIQUID, 0, 0, SCREEN_W, SCREEN_H, 255); }

/* ------------------------------------------------------------------ painting a band */
__attribute__((noinline)) static void paint_fill(const Cmd *k, int y0, int y1) {
  for (int y = y0; y < y1; y++) {
    uint16_t *p = band + (y - by0) * SCREEN_W;
    if (k->alpha >= 252)
      for (int x = k->x0; x < k->x1; x++) p[x] = k->fill.c;
    else
      for (int x = k->x0; x < k->x1; x++) blend(p + x, k->fill.c, k->alpha);
  }
}

#if NP_SOFT_FLOAT
#include "np_fixed.h"
/* (calculators without a floating-point unit: the same in integers, in half pixels) */
__attribute__((noinline)) static void paint_rrect(const Cmd *k, int y0, int y1) {
  int rx = (int)k->rr.x, ry = (int)k->rr.y, rw = (int)k->rr.w, rh = (int)k->rr.h, r = k->rr.r;
  int l2 = 2 * (rx + r), r2 = 2 * (rx + rw - r), t2 = 2 * (ry + r), b2 = 2 * (ry + rh - r);
  int32_t out = (2 * r + 1) * (2 * r + 1), in = 2 * r - 1 >= 0 ? (2 * r - 1) * (2 * r - 1) : -1;
  for (int y = y0; y < y1; y++) {
    uint16_t *p = band + (y - by0) * SCREEN_W;
    int cy = 2 * y + 1, dy = cy < t2 ? t2 - cy : cy > b2 ? cy - b2 : 0;
    for (int x = k->x0; x < k->x1; x++) {
      int cx = 2 * x + 1, dx = cx < l2 ? l2 - cx : cx > r2 ? cx - r2 : 0;
      int a = k->alpha;
      if (dx > 0 && dy > 0) {
        int32_t d = dx * dx + dy * dy;
        if (d >= out) continue;
        if (d > in) a = a * ((2 * r + 1) * 128 - (int)fx_isqrt((uint32_t)d << 14)) >> 8;
      }
      blend(p + x, k->rr.c, (uint32_t)a);
    }
  }
}
#else
__attribute__((noinline)) static void paint_rrect(const Cmd *k, int y0, int y1) {
  float rx = k->rr.x, ry = k->rr.y, rw = k->rr.w, rh = k->rr.h, r = k->rr.r;
  for (int y = y0; y < y1; y++) {
    uint16_t *p = band + (y - by0) * SCREEN_W;
    float cy = y + 0.5f, dy = 0;
    if (cy < ry + r) dy = ry + r - cy;
    else if (cy > ry + rh - r) dy = cy - (ry + rh - r);
    for (int x = k->x0; x < k->x1; x++) {
      float cx = x + 0.5f, dx = 0;
      if (cx < rx + r) dx = rx + r - cx;
      else if (cx > rx + rw - r) dx = cx - (rx + rw - r);
      int a = k->alpha;
      if (dx > 0 && dy > 0) {
        float d = sqrtf(dx * dx + dy * dy), cov = r + 0.5f - d;
        if (cov <= 0) continue;
        if (cov < 1) a = (int)(a * cov);
      }
      blend(p + x, k->rr.c, (uint32_t)a);
    }
  }
}

#endif

typedef uint32_t __attribute__((may_alias)) pair_t;   /* (the band is 4-byte aligned: gfx_init) */
/* a row's pixels [x, x1) in the four colours of its dither, c[x & 3] */
static inline void fill4(uint16_t *p, int x, int x1, const uint16_t c[4]) {
  for (; x < x1 && (x & 3); x++) p[x] = c[x & 3];
  pair_t w01 = c[0] | (uint32_t)c[1] << 16, w23 = c[2] | (uint32_t)c[3] << 16, *q = (pair_t *)(void *)(p + x);
  for (; x + 3 < x1; x += 4, q += 2) q[0] = w01, q[1] = w23;   /* (four pixels at a time) */
  for (; x < x1; x++) p[x] = c[x & 3];
}

__attribute__((noinline)) static void paint_vgrad(const Cmd *k, int y0, int y1) {
  int top = k->grad.y, n = k->grad.h > 1 ? k->grad.h - 1 : 1;
  uint32_t a = k->grad.top, b = k->grad.bottom, c[3];
  for (int y = y0; y < y1; y++) {
    for (int s = 0; s < 3; s++)   /* (red, green, blue, with 8 bits under them) */
      c[s] = (uint32_t)((int)(a >> (16 - 8 * s) & 255) * (n - (y - top)) + (int)(b >> (16 - 8 * s) & 255) * (y - top)) *
             256 / (uint32_t)n;
    uint16_t four[4];
    gfx_dither(c[0], c[1], c[2], y, four);
    fill4(band + (y - by0) * SCREEN_W, k->x0, k->x1, four);
  }
}

__attribute__((noinline)) static void paint_rows(const Cmd *k, int y0, int y1) {
  for (int y = y0; y < y1; y++) fill4(band + (y - by0) * SCREEN_W, k->x0, k->x1, k->rows.rows[y - k->rows.y]);
}

/* the pixels [*x0, *x1) of a row where t = t0 + dt x stays in [lo, hi] */
#if NP_SOFT_FLOAT
/* (no float: floor and ceiling of the divisions) */
static inline int32_t div_floor(int32_t a, int32_t b) {
  int32_t q = a / b;
  return q - ((a % b != 0) && ((a < 0) != (b < 0)));
}
static void span(int32_t t0, int32_t dt, int32_t lo, int32_t hi, int *x0, int *x1) {
  if (dt == 0) {
    if (t0 < lo || t0 > hi) *x1 = *x0;
    return;
  }
  int32_t a = lo - t0, b = hi - t0;
  if (dt < 0) a = -a, b = -b, dt = -dt;
  if (a > b) {
    int32_t s = a;
    a = b, b = s;
  }
  int lo_x = -div_floor(-a, dt), hi_x = div_floor(b, dt) + 1;
  if (lo_x > *x0) *x0 = lo_x;
  if (hi_x < *x1) *x1 = hi_x;
}
#else
static void span(int32_t t0, int32_t dt, int32_t lo, int32_t hi, int *x0, int *x1) {
  if (dt == 0) {
    if (t0 < lo || t0 > hi) *x1 = *x0;
    return;
  }
  /* x where t crosses lo and hi */
  float a = (float)(lo - t0) / dt, b = (float)(hi - t0) / dt;
  if (a > b) {
    float s = a;
    a = b, b = s;
  }
  int lo_x = (int)ceilf(a), hi_x = (int)floorf(b) + 1;
  if (lo_x > *x0) *x0 = lo_x;
  if (hi_x < *x1) *x1 = hi_x;
}
#endif

/* four texels (premultiplied) mixed for the fractions of (u, v) and faded by ga, over the pixel (as paint_image) */
static inline void mix4(uint16_t *p, uint32_t c00, uint32_t c01, uint32_t c10, uint32_t c11, int32_t u, int32_t v,
                        uint32_t ga) {
  if (!((c00 | c01 | c10 | c11) >> 24)) return;   /* (all four see-through) */
  uint32_t fu = (u >> 12) & 15, fv = (v >> 12) & 15;
  uint32_t w11 = fu * fv, w01 = fu * (16 - fv), w10 = (16 - fu) * fv, w00 = 256 - w11 - w01 - w10;
  uint32_t rb = ((c00 & 0xFF00FF) * w00 + (c01 & 0xFF00FF) * w01 + (c10 & 0xFF00FF) * w10 + (c11 & 0xFF00FF) * w11) >> 8;
  uint32_t ag = (((c00 >> 8) & 0xFF00FF) * w00 + ((c01 >> 8) & 0xFF00FF) * w01 + ((c10 >> 8) & 0xFF00FF) * w10 +
                 ((c11 >> 8) & 0xFF00FF) * w11) >> 8;
  if (ga < 255) rb = (rb & 0xFF00FF) * ga >> 8, ag = (ag & 0xFF00FF) * ga >> 8;
  uint32_t a = (ag >> 16) & 255;
  if (a >= 3) over(p, rb & 255, ag & 255, (rb >> 16) & 255, a);
}

/* (u and v held in the picture: a menu's picture drawn bigger goes on half a pixel past its edge pixels, as far as
 * its drawing reaches; the road's pictures stop at their edge pixels' centres, their edges being see-through) */
static inline int32_t clamp16(int32_t t, int32_t hi) { return t < 0 ? 0 : t > hi ? hi : t; }

/* a texel of rows r0 and r1 mixed for fv (0-16 / 16): its red and blue, and its green and alpha, 0xFF00FF each */
static inline void vmix(uint32_t c0, uint32_t c1, uint32_t fv, uint32_t *rb, uint32_t *ag) {
  *rb = ((c0 & 0xFF00FF) * (16 - fv) + (c1 & 0xFF00FF) * fv) >> 4 & 0xFF00FF;
  *ag = (((c0 >> 8) & 0xFF00FF) * (16 - fv) + ((c1 >> 8) & 0xFF00FF) * fv) >> 4 & 0xFF00FF;
}

/* a row of a level picture (v the same all along it: the menus' pictures drawn bigger, the clouds, the dashboard):
 * each pair of texels mixed down once, then across for each pixel; pixels n from p, u from u by ua (16.16) */
static void level_row(uint16_t *p, int n, int32_t u, int32_t ua, int32_t umax, const uint8_t *r0, const uint8_t *r1,
                      int b, const uint32_t *pal, uint32_t fv, uint32_t ga) {
  int last = -1;
  uint32_t rb0 = 0, ag0 = 0, rb1 = 0, ag1 = 0;
  for (; n > 0; n--, p++, u += ua) {
    int32_t cu = clamp16(u, umax);
    int iu = cu >> 16;
    if (iu != last) {
      unsigned iu1 = (cu < umax) ? (unsigned)iu + 1 : (unsigned)iu;
      vmix(pal[img_texel(r0, (unsigned)iu, b)], pal[img_texel(r1, (unsigned)iu, b)], fv, &rb0, &ag0);
      vmix(pal[img_texel(r0, iu1, b)], pal[img_texel(r1, iu1, b)], fv, &rb1, &ag1);
      last = iu;
    }
    if (!(ag0 | ag1)) continue;   /* (all see-through) */
    uint32_t fu = (uint32_t)(cu >> 12) & 15;
    uint32_t rb = (rb0 * (16 - fu) + rb1 * fu) >> 4 & 0xFF00FF, ag = (ag0 * (16 - fu) + ag1 * fu) >> 4 & 0xFF00FF;
    if (ga < 255) rb = (rb * ga >> 8) & 0xFF00FF, ag = (ag * ga >> 8) & 0xFF00FF;
    uint32_t a = ag >> 16;
    if (a >= 3) over(p, rb & 255, ag & 255, rb >> 16, a);
  }
}

static inline __attribute__((always_inline)) void image(const Cmd *k, int y0, int y1, int b) {
  const Img *im = k->image.im;
  const uint32_t *pal = img_pal(im);
  const uint8_t *px = img_px(im);
  int w = im->w, h = im->h, stride = (int)img_stride(im, (unsigned)w);
  int32_t umax = (w - 1) << 16, vmax = (h - 1) << 16, edge = im->ppm4 ? 0 : 0x7FFF;   /* (clamp16) */
  uint32_t ga = k->alpha;
  for (int y = y0; y < y1; y++) {
    int32_t ur = k->image.u0 + k->image.ub * y, vr = k->image.v0 + k->image.vb * y;
    int x0 = k->x0, x1 = k->x1;
    span(ur, k->image.ua, -edge, umax + edge, &x0, &x1);
    span(vr, k->image.va, -edge, vmax + edge, &x0, &x1);
    if (x0 >= x1) continue;
    int32_t u = ur + k->image.ua * x0, v = vr + k->image.va * x0;
    uint16_t *p = band + (y - by0) * SCREEN_W + x0;
    if (!k->image.va) {
      int32_t cv = clamp16(v, vmax);
      const uint8_t *r0 = px + (cv >> 16) * stride, *r1 = (cv >> 16) < h - 1 ? r0 + stride : r0;
      level_row(p, x1 - x0, u, k->image.ua, umax, r0, r1, b, pal, (uint32_t)(cv >> 12) & 15, ga);
      continue;
    }
    for (int x = x0; x < x1; x++, p++, u += k->image.ua, v += k->image.va) {
      int32_t cu = clamp16(u, umax), cv = clamp16(v, vmax);
      unsigned iu = (unsigned)cu >> 16, iv = (unsigned)cv >> 16, iu1 = iu < (unsigned)w - 1 ? iu + 1 : iu;
      const uint8_t *r0 = px + iv * (unsigned)stride, *r1 = iv < (unsigned)h - 1 ? r0 + stride : r0;
      mix4(p, pal[img_texel(r0, iu, b)], pal[img_texel(r0, iu1, b)], pal[img_texel(r1, iu, b)], pal[img_texel(r1, iu1, b)],
           cu, cv, ga);
    }
  }
}
__attribute__((noinline)) static void paint_image(const Cmd *k, int y0, int y1) {
  int b = img_bits(k->image.im);
  if (b == 2) image(k, y0, y1, 2);
  else image(k, y0, y1, b);
}

/* a cropped picture's texel (u, v) from its crop's top-left: see-through outside it */
static inline uint32_t crop_texel(const uint32_t *pal, const uint8_t *px, int stride, int b, int cw, int ch, int u, int v,
                                  uint32_t clear) {
  return (unsigned)u < (unsigned)cw && (unsigned)v < (unsigned)ch ? pal[img_texel(px + v * stride, (unsigned)u, b)] : clear;
}

/* paint_image for a cropped picture: the texels around its crop are see-through, so only the pixels whose filter
 * reaches the crop are painted (with a texel to spare), and inside it the texels are read straight */
static inline __attribute__((always_inline)) void image_cropped(const Cmd *k, int y0, int y1, int b) {
  const Img *im = k->image.im;
  const uint32_t *pal = img_pal(im);
  const uint8_t *px = img_px(im), *crop = img_crop(im);
  int w = im->w, h = im->h, cx = crop[0], cy = crop[1], cw = crop[2], ch = crop[3];
  int stride = (int)img_stride(im, (unsigned)cw);
  int32_t umax = (w - 1) << 16, vmax = (h - 1) << 16;
  int32_t ulo = cx > 2 ? (cx - 2) << 16 : 0, uhi = cx + cw + 1 < w - 1 ? (cx + cw + 1) << 16 : umax;
  int32_t vlo = cy > 2 ? (cy - 2) << 16 : 0, vhi = cy + ch + 1 < h - 1 ? (cy + ch + 1) << 16 : vmax;
  uint32_t clear = pal[im->clear], ga = k->alpha;
  for (int y = y0; y < y1; y++) {
    int32_t ur = k->image.u0 + k->image.ub * y, vr = k->image.v0 + k->image.vb * y;
    int x0 = k->x0, x1 = k->x1;
    span(ur, k->image.ua, ulo, uhi, &x0, &x1);
    span(vr, k->image.va, vlo, vhi, &x0, &x1);
    if (x0 >= x1) continue;
    int32_t u = ur + k->image.ua * x0, v = vr + k->image.va * x0;
    uint16_t *p = band + (y - by0) * SCREEN_W + x0;
    for (int x = x0; x < x1; x++, p++, u += k->image.ua, v += k->image.va) {
      int iu = u >> 16, iv = v >> 16;
      if ((unsigned)iu > (unsigned)(w - 1) || (unsigned)iv > (unsigned)(h - 1)) continue;   /* (rounding at the ends) */
      int cu = iu - cx, cv = iv - cy;
      uint32_t c00, c01, c10, c11;
      if ((unsigned)cu < (unsigned)(cw - 1) && (unsigned)cv < (unsigned)(ch - 1)) {
        const uint8_t *r0 = px + cv * stride, *r1 = r0 + stride;
        c00 = pal[img_texel(r0, (unsigned)cu, b)], c01 = pal[img_texel(r0, (unsigned)cu + 1, b)];
        c10 = pal[img_texel(r1, (unsigned)cu, b)], c11 = pal[img_texel(r1, (unsigned)cu + 1, b)];
      } else {   /* on the crop's edge */
        int cu1 = iu < w - 1 ? cu + 1 : cu, cv1 = iv < h - 1 ? cv + 1 : cv;
        c00 = crop_texel(pal, px, stride, b, cw, ch, cu, cv, clear), c01 = crop_texel(pal, px, stride, b, cw, ch, cu1, cv, clear);
        c10 = crop_texel(pal, px, stride, b, cw, ch, cu, cv1, clear), c11 = crop_texel(pal, px, stride, b, cw, ch, cu1, cv1, clear);
      }
      mix4(p, c00, c01, c10, c11, u, v, ga);
    }
  }
}
/* (16 colours, the most of them, made apart: its pixels read quicker) */
__attribute__((noinline)) static void paint_image_cropped(const Cmd *k, int y0, int y1) {
  int b = img_bits(k->image.im);
  if (b == 2) image_cropped(k, y0, y1, 2);
  else image_cropped(k, y0, y1, b);
}

/* a picture at its size times its zoom (each of its pixels a square of them, not filtered), its top-left on a pixel;
 * a cropped one only in its crop (around it, it is see-through) */
static inline __attribute__((always_inline)) void blit_rows(const Cmd *k, int y0, int y1, int b) {
  const Img *im = k->blit.im;
  const uint32_t *pal = img_pal(im);
  const uint8_t *px = img_px(im);
  uint32_t ga = k->alpha;
  int zs = k->blit.zs, cx = 0, cy = 0, cw = im->w, ch = im->h;
  if (im->flags & IMG_CROPPED) {
    const uint8_t *c = img_crop(im);
    cx = c[0], cy = c[1], cw = c[2], ch = c[3];
  }
  int ox = k->blit.x + (cx << zs), oy = k->blit.y + (cy << zs), x0 = k->x0, x1 = k->x1;
  if (x0 < ox) x0 = ox;
  if (x1 > ox + (cw << zs)) x1 = ox + (cw << zs);
  if (y0 < oy) y0 = oy;
  if (y1 > oy + (ch << zs)) y1 = oy + (ch << zs);
  if (x0 >= x1 || y0 >= y1) return;
  bool solid = im->flags & IMG_OPAQUE && ga == 255;
  const uint16_t *pal565 = solid ? img_pal565(im) : NULL;
  int stride = (int)img_stride(im, (unsigned)cw);
  for (int y = y0; y < y1; y++) {
    const uint8_t *src = px + ((y - oy) >> zs) * stride;
    uint16_t *p = band + (y - by0) * SCREEN_W;
    for (int x = x0; x < x1;) {   /* (a pixel of the picture at a time: 1 << zs of the screen's) */
      unsigned u = (unsigned)(x - ox) >> zs;
      int xe = ox + (int)((u + 1) << zs);
      if (xe > x1) xe = x1;
      if (solid) {
        for (uint16_t c = pal565[img_texel(src, u, b)]; x < xe; x++) p[x] = c;
        continue;
      }
      uint32_t c = pal[img_texel(src, u, b)], a = c >> 24;
      if (!a) {
        x = xe;
        continue;
      }
      if (ga < 255) {
        uint32_t rb = (c & 0xFF00FF) * ga >> 8, g = ((c >> 8) & 0xFF00FF) * ga >> 8;
        c = (rb & 0xFF00FF) | (g & 0xFF00FF) << 8, a = c >> 24;
      }
      for (; x < xe; x++) over(p + x, c & 255, (c >> 8) & 255, (c >> 16) & 255, a);
    }
  }
}
__attribute__((noinline)) static void paint_blit(const Cmd *k, int y0, int y1) {
  int b = img_bits(k->blit.im);
  if (b == 2) blit_rows(k, y0, y1, 2);
  else blit_rows(k, y0, y1, b);
}

/* row v of a tiled picture (the menus'), the whole of it (see-through around a crop), as colour indices */
static void tiled_row(const Img *im, int v, uint8_t *out) {
  const uint8_t *px = img_px(im);
  int w = im->w, h = im->h;
  if (im->flags & IMG_CROPPED) {
    const uint8_t *c = img_crop(im);
    memset(out, im->clear, w);
    if (v < c[1] || v >= c[1] + c[3]) return;
    out += c[0], v -= c[1], w = c[2], h = c[3];
  }
  int cols = (w + 7) >> 3, ry = v & 7;
  const uint8_t *at = px + 2 * (v >> 3) * cols, *tiles = px + 2 * cols * ((h + 7) >> 3);
  for (int tx = 0; tx < cols; tx++, out += 8) {
    const uint8_t *t = tiles + (at[2 * tx] | at[2 * tx + 1] << 8);
    int n = *t++, tw = w - 8 * tx < 8 ? w - 8 * tx : 8;
    int bits = n <= 1 ? 0 : n == 2 ? 1 : n <= 4 ? 2 : 4;
    const uint8_t *in = t + n + ry * bits;   /* (a whole tile's row: from a whole byte) */
    if (!n) memcpy(out, t + ry * tw, tw);
    else if (n == 1) memset(out, t[0], tw);
    else if (tw < 8)
      for (int i = 0, bit = ry * tw * bits; i < tw; i++, bit += bits)
        out[i] = t[(t[n + (bit >> 3)] >> (8 - bits - (bit & 7))) & ((1 << bits) - 1)];
    else if (bits == 4)
      for (int i = 0; i < 8; i += 2) out[i] = t[in[i >> 1] >> 4], out[i + 1] = t[in[i >> 1] & 15];
    else if (bits == 2)
      for (int i = 0; i < 8; i += 4) {
        uint8_t b = in[i >> 2];
        out[i] = t[b >> 6], out[i + 1] = t[b >> 4 & 3], out[i + 2] = t[b >> 2 & 3], out[i + 3] = t[b & 3];
      }
    else
      for (int i = 0; i < 8; i++) out[i] = t[in[0] >> (7 - i) & 1];
  }
}

/* paint_image for a tiled picture: level, its rows unpacked (the last two kept); turned, each texel looked up */
__attribute__((noinline)) static void paint_image_tiled(const Cmd *k, int y0, int y1) {
  const Img *im = k->image.im;
  const uint32_t *pal = img_pal(im);
  const uint8_t *px = img_px(im);
  int w = im->w, h = im->h;
  int32_t umax = (w - 1) << 16, vmax = (h - 1) << 16, edge = 0x7FFF;   /* (clamp16) */
  uint32_t ga = k->alpha;
  bool level = !k->image.ub && !k->image.va;
  uint8_t rows[2][SCREEN_W];
  int have[2] = {-1, -1};
  for (int y = y0; y < y1; y++) {
    int32_t ur = k->image.u0 + k->image.ub * y, vr = k->image.v0 + k->image.vb * y;
    int x0 = k->x0, x1 = k->x1;
    span(ur, k->image.ua, -edge, umax + edge, &x0, &x1);
    span(vr, k->image.va, -edge, vmax + edge, &x0, &x1);
    if (x0 >= x1) continue;
    int32_t u = ur + k->image.ua * x0, v = vr + k->image.va * x0;
    uint16_t *p = band + (y - by0) * SCREEN_W + x0;
    if (!level) {
      for (int x = x0; x < x1; x++, p++, u += k->image.ua, v += k->image.va) {
        int32_t cu = clamp16(u, umax), cv = clamp16(v, vmax);
        int iu = cu >> 16, iv = cv >> 16, iu1 = iu < w - 1 ? iu + 1 : iu, iv1 = iv < h - 1 ? iv + 1 : iv;
        mix4(p, pal[img_tile_index(im, px, iu, iv)], pal[img_tile_index(im, px, iu1, iv)],
             pal[img_tile_index(im, px, iu, iv1)], pal[img_tile_index(im, px, iu1, iv1)], cu, cv, ga);
      }
      continue;
    }
    v = clamp16(v, vmax);   /* (the same along the row) */
    int iv = v >> 16, iv1 = iv < h - 1 ? iv + 1 : iv;
    const uint8_t *r0 = NULL, *r1 = NULL;
    for (int s = 0; s < 2; s++) {
      if (have[s] == iv) r0 = rows[s];
      if (have[s] == iv1) r1 = rows[s];
    }
    if (!r0) {
      int s = r1 == rows[0];
      tiled_row(im, have[s] = iv, rows[s]);
      r0 = rows[s];
    }
    if (!r1) {
      int s = r0 == rows[0];
      tiled_row(im, have[s] = iv1, rows[s]);
      r1 = rows[s];
    }
    level_row(p, x1 - x0, u, k->image.ua, umax, r0, r1, 3, pal, (uint32_t)(v >> 12) & 15, ga);
  }
}

/* paint_blit for a tiled picture: each row unpacked, then as paint_blit */
__attribute__((noinline)) static void paint_blit_tiled(const Cmd *k, int y0, int y1) {
  const Img *im = k->blit.im;
  const uint32_t *pal = img_pal(im);
  uint32_t ga = k->alpha;
  int x0 = k->x0, x1 = k->x1;
  if (im->flags & IMG_CROPPED) {   /* (only its crop) */
    const uint8_t *c = img_crop(im);
    if (x0 < k->blit.x + c[0]) x0 = k->blit.x + c[0];
    if (x1 > k->blit.x + c[0] + c[2]) x1 = k->blit.x + c[0] + c[2];
    if (y0 < k->blit.y + c[1]) y0 = k->blit.y + c[1];
    if (y1 > k->blit.y + c[1] + c[3]) y1 = k->blit.y + c[1] + c[3];
  }
  bool solid = im->flags & IMG_OPAQUE && ga == 255;
  const uint16_t *pal565 = solid ? img_pal565(im) : NULL;
  uint8_t row[SCREEN_W];
  for (int y = y0; y < y1 && x0 < x1; y++) {
    tiled_row(im, y - k->blit.y, row);
    const uint8_t *src = row + x0 - k->blit.x;
    uint16_t *p = band + (y - by0) * SCREEN_W;
    if (solid) {
      for (int x = x0; x < x1; x++) p[x] = pal565[*src++];
      continue;
    }
    for (int x = x0; x < x1; x++) {
      uint32_t c = pal[*src++], a = c >> 24;
      if (!a) continue;
      if (ga < 255) {
        uint32_t rb = (c & 0xFF00FF) * ga >> 8, g = ((c >> 8) & 0xFF00FF) * ga >> 8;
        c = (rb & 0xFF00FF) | (g & 0xFF00FF) << 8, a = c >> 24;
      }
      over(p + x, c & 255, (c >> 8) & 255, (c >> 16) & 255, a);
    }
  }
}

/* text: each glyph's pixels (res.h: 1 half the outline, 2 the outline, 3 the letter), font_scale times as big */
__attribute__((noinline)) static void paint_text(const Cmd *k, int y0, int y1) {
  const Font *f = font(k->text.font);
  const Glyph *gl = font_glyphs(f);
  const uint8_t *bits = font_bits(f);
  int s = font_scale(k->text.font), pen = k->text.x;
  uint16_t c = k->text.c, oc = k->text.oc;
  for (const char *t = k->text.s; *t; t++) {
    int ci = (uint8_t)*t - f->first;
    if (ci < 0 || ci >= f->count) continue;
    const Glyph *g = &gl[ci];
    int gx = pen + g->x * s, gy = k->text.y + g->y * s, gw = g->w;
    pen += g->adv * s;
    int ya = gy > y0 ? gy : y0, yb = gy + g->h * s < y1 ? gy + g->h * s : y1;
    const uint8_t *bm = bits + g->off;
    for (int y = ya; y < yb; y++) {
      uint16_t *p = band + (y - by0) * SCREEN_W;
      unsigned pos = (unsigned)((y - gy) / s * gw);
      for (int i = 0, x = gx; i < gw; i++, pos++, x += s) {
        unsigned v = bm[pos >> 2] >> (6 - 2 * (pos & 3)) & 3;
        if (!v) continue;
        for (int j = x; j < x + s; j++) {
          if ((unsigned)j >= SCREEN_W) continue;
          if (v == 3) p[j] = c;
          else if (v == 2) p[j] = oc;
          else blend(p + j, oc, 128);
        }
      }
    }
  }
}

#if NP_SOFT_FLOAT
/* (in 1/256 pixels; the float one for a circle too big for 32 bits) */
static void paint_circle_f(const Cmd *k, int y0, int y1, bool ring);
__attribute__((noinline)) static void paint_circle(const Cmd *k, int y0, int y1, bool ring) {
  int32_t cx = (int32_t)fx_from_float(k->circle.x, 8), cy = (int32_t)fx_from_float(k->circle.y, 8);
  int32_t r = (int32_t)fx_from_float(k->circle.r, 8), t = ring ? (int32_t)fx_from_float(k->circle.t, 8) : 0;
  if (r >= 160 << 8) {
    paint_circle_f(k, y0, y1, ring);
    return;
  }
  /* (no square root where both coverages reach 1) */
  int32_t ri = r - 128, ro = r + 128, rh = r - t + 128;
  uint32_t out = (uint32_t)(ro * ro), in = ri > 0 ? (uint32_t)(ri * ri) : 0, hole = ring && rh > 0 ? (uint32_t)(rh * rh) : 0;
  for (int y = y0; y < y1; y++) {
    uint16_t *p = band + (y - by0) * SCREEN_W;
    int32_t dy = (y << 8) + 128 - cy;
    for (int x = k->x0; x < k->x1; x++) {
      int32_t dx = (x << 8) + 128 - cx;
      uint32_t d2 = (uint32_t)(dx * dx) + (uint32_t)(dy * dy);
      if (d2 >= out) continue;
      int32_t cov = 256;
      if (ri <= 0 || d2 > in || d2 < hole) {
        int32_t d = (int32_t)fx_isqrt(d2);
        cov = r + 128 - d;
        if (cov <= 0) continue;
        if (ring) {
          int32_t inn = d - (r - t) + 128;
          if (inn <= 0) continue;
          if (inn < cov) cov = inn;
        }
        if (cov > 256) cov = 256;
      }
      blend(p + x, k->circle.c, (uint32_t)(k->alpha * cov >> 8));
    }
  }
}
static void paint_circle_f(const Cmd *k, int y0, int y1, bool ring) {
#else
__attribute__((noinline)) static void paint_circle(const Cmd *k, int y0, int y1, bool ring) {
#endif
  float cx = k->circle.x, cy = k->circle.y, r = k->circle.r, t = k->circle.t;
  for (int y = y0; y < y1; y++) {
    uint16_t *p = band + (y - by0) * SCREEN_W;
    float dy = y + 0.5f - cy;
    for (int x = k->x0; x < k->x1; x++) {
      float dx = x + 0.5f - cx, d = sqrtf(dx * dx + dy * dy), cov = r + 0.5f - d;
      if (cov <= 0) continue;
      if (ring) {
        float in = d - (r - t) + 0.5f;
        if (in <= 0) continue;
        if (in < cov) cov = in;
      }
      blend(p + x, k->circle.c, (uint32_t)(k->alpha * (cov > 1 ? 1 : cov)));
    }
  }
}

#if NP_SOFT_FLOAT
/* (in 1/256 pixels: along the tube and across it, its direction in 1/4096ths; the square root only at the rounded ends
 * and the edge's last pixel) */
__attribute__((noinline)) static void paint_tube(const Cmd *k, int y0, int y1) {
  float fdx = k->tube.bx - k->tube.ax, fdy = k->tube.by - k->tube.ay, fl = __builtin_sqrtf(fdx * fdx + fdy * fdy);
  int32_t ax = (int32_t)fx_from_float(k->tube.ax, 8), ay = (int32_t)fx_from_float(k->tube.ay, 8);
  int32_t len = (int32_t)fx_from_float(fl, 8), e = (int32_t)fx_from_float(k->tube.r, 8) + 128, e2 = e * e;
  int32_t ux = 4096, uy = 0;
  if (fl > 0) ux = (int32_t)fx_from_float(fdx / fl, 12), uy = (int32_t)fx_from_float(fdy / fl, 12);
  for (int y = y0; y < y1; y++) {
    uint16_t *p = band + (y - by0) * SCREEN_W;
    int32_t qy = (y << 8) + 128 - ay;
    for (int x = k->x0; x < k->x1; x++) {
      int32_t qx = (x << 8) + 128 - ax, along = (qx * ux + qy * uy) >> 12, across = (qy * ux - qx * uy) >> 12;
      if (across < 0) across = -across;
      if (across >= e || along <= -e || along >= len + e) continue;
      int32_t cov;
      if (along < 0 || along > len) {
        int32_t o = along < 0 ? along : along - len, d2 = o * o + across * across;
        if (d2 >= e2) continue;
        cov = e - (int32_t)fx_isqrt((uint32_t)d2);
      } else
        cov = e - across;
      blend(p + x, k->tube.c, (uint32_t)(k->alpha * (cov > 256 ? 256 : cov) >> 8));
    }
  }
}
#else
__attribute__((noinline)) static void paint_tube(const Cmd *k, int y0, int y1) {
  float ax = k->tube.ax, ay = k->tube.ay, dx = k->tube.bx - ax, dy = k->tube.by - ay, r = k->tube.r;
  float l = dx * dx + dy * dy, inv = l > 0 ? 1 / l : 0;
  for (int y = y0; y < y1; y++) {
    uint16_t *p = band + (y - by0) * SCREEN_W;
    float qy = y + 0.5f - ay;
    for (int x = k->x0; x < k->x1; x++) {
      float qx = x + 0.5f - ax, t = (qx * dx + qy * dy) * inv;
      t = t < 0 ? 0 : t > 1 ? 1 : t;
      float ex = qx - t * dx, ey = qy - t * dy, d = ex * ex + ey * ey, e = r + 0.5f;
      if (d >= e * e) continue;
      float cov = e - sqrtf(d);
      blend(p + x, k->tube.c, (uint32_t)(k->alpha * (cov > 1 ? 1 : cov)));
    }
  }
}

#endif

/* The ground: rock or soil under the surface line (and over the ceiling's), then the surface strip along it. */
/* (a picture of the ground: a square of 128 >> sh pixels, each drawn 1 << sh wide and high) */
/* the ground's picture (a square of 128 >> gshift pixels, 32 x 32 at most, each drawn 1 << gshift wide and high) in
 * RGB565, worked out once for a stage: its pixels are then copied straight */
static uint16_t gcache[32 * 32];
static const Img *gcache_of;
static int gshift, gside;

static void ground_cache(const Img *gi) {
  if (gcache_of == gi) return;
  gshift = 2, gside = 32;
  while (gside > gi->w && gshift < 7) gside >>= 1, gshift++;
  const uint16_t *pal = img_pal565(gi);
  const uint8_t *px = img_px(gi);
  for (int v = 0; v < gside; v++)
    for (int u = 0; u < gside; u++)
      gcache[v * gside + u] = pal[img_texel(px + v * img_stride(gi, gi->w), (unsigned)u, img_bits(gi))];
  gcache_of = gi;
}

__attribute__((noinline)) static void paint_ground(int y0, int y1) {
  const Ground *g = &gfx_ground;
  ground_cache(img(g->ground));   /* (the ceiling's ground is the same picture: Ground) */
  if (y1 > g->bottom) y1 = g->bottom;
  /* each row's line of the ground's picture, then column by column only the rows under the line (over the
   * ceiling's) */
  const uint16_t *grow[GFX_BAND];
  for (int y = y0; y < y1; y++) grow[y - y0] = gcache + (((g->gv0 + g->gdv * y) >> 16 & 127) >> gshift) * gside;
  for (int x = 0; x < SCREEN_W; x++) {
    unsigned u = (unsigned)g->gu[x] >> gshift;
    int ys = (g->floor[x] + 3) >> 3;   /* the first row whose centre is under the line */
    if (ys < y0) ys = y0;
    uint16_t *p = band + (ys - by0) * SCREEN_W + x;
    for (int y = ys; y < y1; y++, p += SCREEN_W) *p = grow[y - y0][u];
    if (g->ceiling) {
      int ye = ((g->ceil[x] - 4) >> 3) + 1;   /* past the last row whose centre is over the ceiling's line */
      if (ye > y1) ye = y1;
      p = band + (y0 - by0) * SCREEN_W + x;
      for (int y = y0; y < ye; y++, p += SCREEN_W) *p = grow[y - y0][u];
    }
  }
  /* the strips: 16 rows of picture over above + below rows of the screen */
  const Img *si = img(g->surf), *cs = img(g->csurf);
  const uint32_t *spal = img_pal(si), *cspal = img_pal(cs);
  const uint8_t *spx = img_px(si), *cspx = img_px(cs);
  int span8 = (g->above + g->below) * 8, sh = si->h, sb = img_bits(si), csb = img_bits(cs);
  unsigned sst = img_stride(si, si->w), csst = img_stride(cs, cs->w);
  if (span8 <= 0) return;
  for (int x = 0; x < SCREEN_W; x++) {
    unsigned su = g->su[x] * si->w >> 8, csu = g->su[x] * cs->w >> 8;   /* (the strips' pictures are 256 wide or less) */
    for (int pass = 0; pass < 1 + g->ceiling; pass++) {
      int line = pass ? g->ceil[x] : g->floor[x];
      int top8 = pass ? line - g->below * 8 : line - g->above * 8;   /* (the ceiling's strip hangs flipped) */
      int ya = (top8 >> 3) - 1, yb = ((top8 + span8) >> 3) + 1;
      if (ya < y0) ya = y0;
      if (yb > y1) yb = y1;
      for (int y = ya; y < yb; y++) {
        int t = (y * 8 + 4 - top8) * sh * 16 / span8;   /* 1/16 of a strip row */
        if (t < 0 || t >= sh << 4) continue;
        int row = t >> 4;
        if (pass) row = sh - 1 - row;
        uint32_t c = pass ? cspal[img_texel(cspx + row * csst, csu, csb)] : spal[img_texel(spx + row * sst, su, sb)];
        uint32_t a = c >> 24;
        if (a < 3) continue;
        over(band + (y - by0) * SCREEN_W + x, c & 255, (c >> 8) & 255, (c >> 16) & 255, a);
      }
    }
  }
}

/* A pit's mud or lava: from its surface's line down to the ground's, the pit's picture's rows by the depth */
__attribute__((noinline)) static void paint_liquid(int y0, int y1) {
  const Ground *g = &gfx_ground;
  const Img *li = img(g->lpic);
  const uint16_t *pal = img_pal565(li);
  const uint8_t *px = img_px(li);
  int h = li->h, w = li->w, b = img_bits(li);
  unsigned st = img_stride(li, li->w);
  if (y1 > g->bottom) y1 = g->bottom;
  for (int x = 0; x < SCREEN_W; x++) {
    int top8 = g->liquid[x];
    if (top8 >= g->floor[x]) continue;
    int ya = (top8 + 3) >> 3, yb = (g->floor[x] + 3) >> 3;
    if (ya < y0) ya = y0;
    if (yb > y1) yb = y1;
    int u = (g->gu[x] * w) >> 7;
    for (int y = ya; y < yb; y++) {
      int32_t v = (int32_t)((int64_t)(y * 8 + 4 - top8) * g->ldv >> 3) >> 16;
      if (v >= h) v = h - 1;
      if (v < 0) v = 0;
      band[(y - by0) * SCREEN_W + x] = pal[img_texel(px + v * st, (unsigned)u, b)];
    }
  }
}

void gfx_end(void) {
  for (by0 = 0; by0 < SCREEN_H; by0 = by1) {
    by1 = by0 + GFX_BAND < SCREEN_H ? by0 + GFX_BAND : SCREEN_H;
    for (int i = 0; i < ncmds; i++) {
      const Cmd *k = &cmds[i];
      int y0 = k->y0 > by0 ? k->y0 : by0, y1 = k->y1 < by1 ? k->y1 : by1;
      if (y0 >= y1) continue;
      switch (k->type) {
        case C_FILL: paint_fill(k, y0, y1); break;
        case C_RRECT: paint_rrect(k, y0, y1); break;
        case C_VGRAD: paint_vgrad(k, y0, y1); break;
        case C_ROWS: paint_rows(k, y0, y1); break;
        case C_IMAGE:
          if (k->image.im->flags & IMG_TILED) paint_image_tiled(k, y0, y1);
          else if (k->image.im->flags & IMG_CROPPED) paint_image_cropped(k, y0, y1);
          else paint_image(k, y0, y1);
          break;
        case C_BLIT:
          if (k->blit.im->flags & IMG_TILED) paint_blit_tiled(k, y0, y1);
          else paint_blit(k, y0, y1);
          break;
        case C_TEXT: paint_text(k, y0, y1); break;
        case C_CIRCLE: paint_circle(k, y0, y1, false); break;
        case C_RING: paint_circle(k, y0, y1, true); break;
        case C_TUBE: paint_tube(k, y0, y1); break;
        case C_GROUND: paint_ground(y0, y1); break;
        case C_LIQUID: paint_liquid(y0, y1); break;
      }
    }
    plat_push(0, by0, SCREEN_W, by1 - by0, band);
  }
}

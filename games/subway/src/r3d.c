/* The 3D renderer (r3d.h): polygons in a list, drawn band by band with a depth buffer. */
#include "r3d.h"

#define NEAR 0.35f
#define FAR 240.0f
#define ZK 22000.0f      /* depths are ZK / z: 62857 at the near plane, larger is nearer */
#define MAXP 1600        /* polygons a frame */
#define MAXV 5400        /* their corners */
#define MAXA 3600        /* corners with a light level and a place in a picture */
#define MAXT 480         /* textured faces in perspective */
#define MAXN 14          /* corners of a polygon once cut */
#define SUB 8.0f         /* corners are kept in 1/8 pixels */
#define GUARD 1900.0f    /* (so they may lie at most this far from the screen's middle) */

enum { K_FLAT, K_SHADE, K_TEX, K_PERSP };

typedef struct {
  float a, b, c;         /* its depth at (sx, sy): a sx + b sy + c */
  uint16_t v0;           /* its first corner */
  uint16_t at;           /* its first corner's light and texture place; a textured face in perspective: its planes (uvs) */
  uint16_t color;        /* RGB565, or the texture's number */
  uint8_t n : 4, kind : 4;   /* (corners: MAXN at most) */
  uint8_t y0, y1;        /* the rows it covers */
  uint8_t alpha;         /* see-through (255: not); textured faces: how much of the picture shows through the haze 0..32 */
  uint8_t near;          /* its nearest depth >> 8: the polygons are drawn nearest first */
} Poly;
_Static_assert(sizeof(Poly) == 24, "a polygon in 24 bytes");
_Static_assert(SCREEN_W * BAND_H >= MAXP + 256, "the depth buffer holds the sort's lists");
typedef struct {
  int16_t x, y;
} Pos;
typedef uint32_t Attr;   /* light (8 bits), u and v (12 bits each, 1/4 texels) */
typedef struct {
  float ua, ub, uc, va, vb, vc;   /* u and v (in texels) times ZK / z, as planes like the depth */
} UV;

/* a corner while being cut: camera space, light, texture place */
typedef struct {
  float x, y, z, s, u, v;
} CV;

uint16_t *r_col;
int r_y0, r_y1;
Camera cam;
float r_haze0 = 60, r_haze1 = 150, r_far = 40;
uint32_t r_haze_rgb = 0xD8F0FF;

/* the frame's lists: in the RAM after the game's own (r_init) */
typedef struct {
  Poly polys[MAXP];
  uint16_t order[MAXP];   /* the see-through ones go last */
  Pos pos[MAXV];
  Attr attr[MAXA];
  UV uvs[MAXT];
  uint16_t zbuf[SCREEN_W * BAND_H] __attribute__((aligned(8)));
} Work;
static Work *work;
#define polys (work->polys)
#define order (work->order)
#define pos (work->pos)
#define attr (work->attr)
#define uvs (work->uvs)
#define zbuf (work->zbuf)
static int npolys, nverts, nattr, nuv, nalpha;
static uint16_t hz;   /* the haze's colour (RGB565), what a picture goes to (r_render) */

void r_set_band_memory(uint16_t *band) { r_col = band; }
uint32_t r_work_size(void) { return sizeof(Work); }
void r_init(void *mem) { work = (Work *)mem; }

void r_sincos(float a, float *s, float *c) {
  a -= (float)(int)(a / 6.2831853f) * 6.2831853f;
  if (a > 3.14159265f) a -= 6.2831853f;
  if (a < -3.14159265f) a += 6.2831853f;
  float a2 = a * a;
  *s = a * (1 - a2 / 6 * (1 - a2 / 20 * (1 - a2 / 42 * (1 - a2 / 72 * (1 - a2 / 110)))));
  *c = 1 - a2 / 2 * (1 - a2 / 12 * (1 - a2 / 30 * (1 - a2 / 56 * (1 - a2 / 90))));
}

void r_camera(float x, float y, float z, float pitch, float f, float cx, float cy) {
  cam.x = x, cam.y = y, cam.z = z, cam.pitch = pitch, cam.f = f, cam.cx = cx, cam.cy = cy;
  r_sincos(pitch, &cam.sp, &cam.cp);
}

bool r_project(V3 p, float *sx, float *sy) {
  V3 v = r_view(p);
  if (v.z < NEAR) return false;
  float k = cam.f / v.z;
  *sx = cam.cx + v.x * k, *sy = cam.cy - v.y * k;
  return true;
}

#ifdef HOST
uint16_t r_heat[SCREEN_W * SCREEN_H];   /* (pixels tried at each place, this frame) */
#endif
void r_begin(void) {
  npolys = nverts = nattr = nuv = nalpha = 0;
#ifdef HOST
  for (int i = 0; i < SCREEN_W * SCREEN_H; i++) r_heat[i] = 0;
#endif
}
int r_count(void) { return npolys; }

uint32_t r_mix888(uint32_t a, uint32_t b, int t) {
  uint32_t rb = (a & 0xFF00FF) * (uint32_t)(256 - t) + (b & 0xFF00FF) * (uint32_t)t;
  uint32_t g = (a & 0x00FF00) * (uint32_t)(256 - t) + (b & 0x00FF00) * (uint32_t)t;
  return ((rb >> 8) & 0xFF00FF) | ((g >> 8) & 0x00FF00);
}

/* a bright cartoon light: tops full, the left a little darker, the right more, fronts in between */
uint32_t r_shade(uint32_t rgb, V3 n) {
  float s = 0.74f + 0.26f * n.y + 0.08f * -n.x - 0.13f * n.z;
  if (s > 1) s = 1;
  if (s < 0.3f) s = 0.3f;
  int k = (int)(s * 256);
  uint32_t r = ((rgb >> 16) & 255) * (uint32_t)k >> 8, g = ((rgb >> 8) & 255) * (uint32_t)k >> 8, b = (rgb & 255) * (uint32_t)k >> 8;
  return r << 16 | g << 8 | b;
}

/* ---------------------------------------------------------------- cutting */
/* keeps the part of the polygon where a x + b y + c z + d >= 0 */
static int cut(const CV *in, int n, CV *out, float a, float b, float c, float d) {
  int m = 0;
  for (int i = 0, j = n - 1; i < n; j = i++) {
    float di = a * in[i].x + b * in[i].y + c * in[i].z + d, dj = a * in[j].x + b * in[j].y + c * in[j].z + d;
    if ((di >= 0) != (dj >= 0) && m < MAXN) {
      float t = dj / (dj - di);
      const CV *p = &in[j], *q = &in[i];
      out[m++] = (CV){p->x + t * (q->x - p->x), p->y + t * (q->y - p->y), p->z + t * (q->z - p->z),
                      p->s + t * (q->s - p->s), p->u + t * (q->u - p->u), p->v + t * (q->v - p->v)};
    }
    if (di >= 0 && m < MAXN) out[m++] = in[i];
  }
  return m;
}

/* the plane through three screen points with values w: w(sx, sy) = a sx + b sy + c */
static bool fit(const float *x, const float *y, const float *w, float *a, float *b, float *c) {
  float x1 = x[1] - x[0], y1 = y[1] - y[0], x2 = x[2] - x[0], y2 = y[2] - y[0];
  float det = x1 * y2 - x2 * y1;
  if (det > -1e-3f && det < 1e-3f) return false;
  float w1 = w[1] - w[0], w2 = w[2] - w[0];
  *a = (w1 * y2 - w2 * y1) / det;
  *b = (x1 * w2 - x2 * w1) / det;
  *c = w[0] - *a * x[0] - *b * y[0];
  return true;
}

#if NP_SOFT_FLOAT
/* ---------------------------------------------------------------- emit in integers
 * (calculators without a floating-point unit: a polygon wholly in front of the near plane and within the guard band,
 * its corners projected in 16.16 with a reciprocal each, its depth and texture planes fitted through the three corners
 * spanning the most, kept as floats as emit keeps them; anything else, or a number too big, goes to emit) */
#include "np_fixed.h"

/* the plane through three screen points (16.16) with values w (2^k): w(x, y) = a x + b y + c, a b c 16.16 of w's
 * unit; false when one passes 2^34 */
static bool fit_fx(const int32_t *x, const int32_t *y, const int64_t *w, int k, int64_t det, int64_t *a, int64_t *b,
                   int64_t *c) {
  int64_t x1 = x[1] - x[0], y1 = y[1] - y[0], x2 = x[2] - x[0], y2 = y[2] - y[0], w1 = w[1] - w[0], w2 = w[2] - w[0];
  *a = fx_div(w1 * y2 - w2 * y1, det, 32 - k), *b = fx_div(x1 * w2 - x2 * w1, det, 32 - k);
  const int64_t big = (int64_t)1 << 34;
  if (*a > big || *a < -big || *b > big || *b < -big) return false;
  *c = (k <= 16 ? w[0] << (16 - k) : w[0] >> (k - 16)) - (*a * x[0] >> 16) - (*b * y[0] >> 16);
  return true;
}

static uint16_t haze_fx(uint16_t color, int64_t zsum, int n) {
  int64_t h0 = fx_from_float(r_haze0, 16) * n, h1 = fx_from_float(r_haze1, 16) * n;
  if (zsum <= h0) return color;
  int64_t k = (zsum - h0) * 256 / (h1 - h0);
  uint32_t c8 = (uint32_t)(color >> 11) * 255 / 31 << 16 | (uint32_t)((color >> 5) & 63) * 255 / 63 << 8 | (uint32_t)(color & 31) * 255 / 31;
  return r_565(r_mix888(c8, r_haze_rgb, k >= 256 ? 256 : (int)k));
}

/* how much of a picture shows through the haze (32: all of it), for depths summing to zsum over n corners */
static int haze_show_fx(int64_t zsum, int n) {
  int64_t h0 = fx_from_float(r_haze0, 16) * n, h1 = fx_from_float(r_haze1, 16) * n;
  if (zsum <= h0) return 32;
  int64_t k = (zsum - h0) * 32 / (h1 - h0);
  return k >= 32 ? 0 : 32 - (int)k;
}

static bool emit_fx(const CV *p, int n, int kind, uint16_t color, int flags, int alpha, uint16_t avg) {
  int32_t X[MAXN], Y[MAXN], Z[MAXN], sx[MAXN], sy[MAXN];
  int64_t w[MAXN];
  const int32_t near = (int32_t)(NEAR * 65536), g = (int32_t)(GUARD * 65536);
  int32_t cx = (int32_t)fx_from_float(cam.cx, 16), cy = (int32_t)fx_from_float(cam.cy, 16);
  int64_t f = fx_from_float(cam.f, 16), zsum = 0;
  int32_t x0 = INT32_MAX, x1 = INT32_MIN, y0 = INT32_MAX, y1 = INT32_MIN;
  for (int i = 0; i < n; i++) {
    if (p[i].x > 30000 || p[i].x < -30000 || p[i].y > 30000 || p[i].y < -30000 || p[i].z > 30000) return false;
    X[i] = (int32_t)fx_from_float(p[i].x, 16), Y[i] = (int32_t)fx_from_float(p[i].y, 16), Z[i] = (int32_t)fx_from_float(p[i].z, 16);
    if (Z[i] < near) return false;
    int sh = __builtin_clz((uint32_t)Z[i]);
    int64_t r = fx_rcp((uint32_t)Z[i] << sh);   /* 2^61 / (z 2^16 2^sh) */
    int64_t qx = ((int64_t)X[i] * r >> (45 - sh)) * f >> 16, qy = ((int64_t)Y[i] * r >> (45 - sh)) * f >> 16;
    if (qx > g || qx < -g || qy > g || qy < -g) return false;
    sx[i] = (int32_t)qx + cx, sy[i] = (int32_t)-qy + cy, w[i] = (int64_t)ZK * r >> (29 - sh);
    if (sx[i] < x0) x0 = sx[i];
    if (sx[i] > x1) x1 = sx[i];
    if (sy[i] < y0) y0 = sy[i];
    if (sy[i] > y1) y1 = sy[i];
    zsum += Z[i];
  }
  if (x1 < 0 || x0 >= SCREEN_W << 16 || y1 < 0 || y0 >= SCREEN_H << 16) return true;
  int64_t area = 0;
  for (int i = 0, j = n - 1; i < n; j = i++) area += (int64_t)sx[j] * sy[i] - (int64_t)sx[i] * sy[j];
  const int64_t tiny = 42949673;   /* (0.01 square pixels) */
  if (area < tiny && !(flags & P_TWOSIDED && area < -tiny)) return true;
  /* the three corners spanning the most: the planes go through them */
  int best = 1;
  int64_t ba = -1;
  for (int i = 1; i + 1 < n; i++) {
    int64_t ar = (int64_t)(sx[i] - sx[0]) * (sy[i + 1] - sy[0]) - (int64_t)(sx[i + 1] - sx[0]) * (sy[i] - sy[0]);
    if (ar < 0) ar = -ar;
    if (ar > ba) ba = ar, best = i;
  }
  int k3[3] = {0, best, best + 1};
  int32_t px[3], py[3];
  int64_t pw[3];
  for (int i = 0; i < 3; i++) px[i] = sx[k3[i]], py[i] = sy[k3[i]], pw[i] = w[k3[i]];
  int64_t det = (int64_t)(px[1] - px[0]) * (py[2] - py[0]) - (int64_t)(px[2] - px[0]) * (py[1] - py[0]);
  if (det > -4294967 && det < 4294967) return false;   /* (under 0.001: emit's Newell plane) */
  int64_t a, b, c;
  if (!fit_fx(px, py, pw, 16, det, &a, &b, &c)) return false;
  if (flags & P_DECAL) c += 3 << 16;
  if (flags & P_DECAL2) c += 6 << 16;
  if (flags & P_DECAL3) c += 9 << 16;
  Poly *q = &polys[npolys];
  q->kind = (uint8_t)kind & 15;
  q->at = 0;
  int64_t wmax = w[0];
  for (int i = 1; i < n; i++) wmax = w[i] > wmax ? w[i] : wmax;
  q->near = (uint8_t)(wmax >= (int64_t)65535 << 16 ? 255 : (int)(wmax >> 24));
  if (kind == K_PERSP) {
    const Texture *t = r_tex[color];
    int64_t far16 = fx_from_float(r_far, 16), h1 = fx_from_float(r_haze1, 16);
    if (t->clear && !avg && nuv >= MAXT) return true;
    if ((!t->clear && (zsum * 5 > h1 * 3 * n || nuv >= MAXT)) || (avg && (zsum > far16 * n || nuv >= MAXT))) {
      uint16_t c0 = avg ? avg : t->pal[t->clear ? 1 : 0];
      uint32_t a8 = (uint32_t)(c0 >> 11) * 255 / 31 << 16 | (uint32_t)((c0 >> 5) & 63) * 255 / 63 << 8 | (uint32_t)(c0 & 31) * 255 / 31;
      color = r_565(r_mix888(a8, 0, 256 - alpha * 8 > 256 ? 0 : 256 - alpha * 8));
      kind = K_FLAT;
      q->kind = K_FLAT;
      alpha = 255;
      flags &= ~P_NOHAZE;
      color = haze_fx(color, zsum, n);
    } else {
      /* u and v over the depth (u w in 1/16 texels) */
      int64_t wu[3], wv[3], ua, ub, uc, va, vb, vc;
      for (int i = 0; i < 3; i++) {
        const CV *pc = &p[k3[i]];
        if (pc->u > 4096 || pc->u < -4096 || pc->v > 4096 || pc->v < -4096) return false;
        wu[i] = fx_from_float(pc->u, 16) * pw[i] >> 28, wv[i] = fx_from_float(pc->v, 16) * pw[i] >> 28;
      }
      if (!fit_fx(px, py, wu, 4, det, &ua, &ub, &uc) || !fit_fx(px, py, wv, 4, det, &va, &vb, &vc)) return false;
      UV *u = &uvs[nuv];
      u->ua = fx_to_float(ua, 16), u->ub = fx_to_float(ub, 16), u->uc = fx_to_float(uc, 16);
      u->va = fx_to_float(va, 16), u->vb = fx_to_float(vb, 16), u->vc = fx_to_float(vc, 16);
      q->at = (uint16_t)nuv++;
      int show = flags & P_NOHAZE ? 32 : haze_show_fx(zsum, n);
      if (alpha > show) alpha = show;
    }
  }
  if (kind == K_FLAT && !(flags & P_NOHAZE)) color = haze_fx(color, zsum, n);
  q->a = fx_to_float(a, 16), q->b = fx_to_float(b, 16), q->c = fx_to_float(c, 16);
  q->color = color;
  q->alpha = (uint8_t)(kind == K_PERSP ? alpha : flags & P_ALPHA ? (alpha > 255 ? 255 : alpha < 0 ? 0 : alpha) : 255);
  q->v0 = (uint16_t)nverts, q->n = (uint8_t)n & 15;
  for (int i = 0; i < n; i++) {
    int32_t xx = sx[i] * 8 + 32768, yy = sy[i] * 8 + 32768;   /* (as (int16_t)(x * SUB + 0.5f)) */
    pos[nverts + i] = (Pos){(int16_t)(xx < 0 ? -(-xx >> 16) : xx >> 16), (int16_t)(yy < 0 ? -(-yy >> 16) : yy >> 16)};
  }
  if (kind == K_SHADE || kind == K_TEX) {
    q->at = (uint16_t)nattr;
    for (int i = 0; i < n; i++) {
      int64_t l = (fx_from_float(p[i].s, 1) + 1) >> 1, u = (fx_from_float(p[i].u, 1) + 1) >> 1, v = (fx_from_float(p[i].v, 1) + 1) >> 1;
      uint32_t lu = l < 0 ? 0 : l > 255 ? 255 : (uint32_t)l, uu = u < 0 ? 0 : u > 4095 ? 4095 : (uint32_t)u,
               vu = v < 0 ? 0 : v > 4095 ? 4095 : (uint32_t)v;
      attr[nattr + i] = lu | uu << 8 | vu << 20;
    }
    nattr += n;
  }
  int iy0 = y0 < 0 ? 0 : (y0 + 32768) >> 16, iy1 = y1 >= SCREEN_H << 16 ? SCREEN_H : (y1 + 32768) >> 16;
  if (iy0 >= iy1) return true;
  q->y0 = (uint8_t)iy0, q->y1 = (uint8_t)iy1;
  nverts += n;
  if (q->alpha != 255 && kind != K_PERSP) nalpha++;
  order[npolys] = (uint16_t)npolys;
  npolys++;
  return true;
}
#endif

/* log2 of x > 0, near enough (a float's exponent and mantissa) */
static inline float lg2(float x) {
  union {
    float f;
    int32_t i;
  } b = {x};
  return (float)(b.i - (127 << 23)) * (1.0f / (1 << 23));
}

/* projects, checks and keeps a polygon in camera space */
static void emit(CV *p, int n, int kind, uint16_t color, int flags, int alpha, uint16_t avg) {
  if (npolys >= MAXP || nverts + MAXN > MAXV || ((kind == K_SHADE || kind == K_TEX) && nattr + MAXN > MAXA)) return;
#if NP_SOFT_FLOAT
  if (emit_fx(p, n, kind, color, flags, alpha, avg)) return;
#endif
  CV b1[MAXN], b2[MAXN];
  /* (minima and maxima without branches: the calculator's floating-point unit has them) */
  float zlo = p[0].z;
  for (int i = 1; i < n; i++) zlo = __builtin_fminf(zlo, p[i].z);
  if (zlo < NEAR) {
    int behind = 0;
    for (int i = 0; i < n; i++) behind += p[i].z < NEAR;
    if (behind == n) return;
    n = cut(p, n, b1, 0, 0, 1, -NEAR);
    if (n < 3) return;
    p = b1;
  }
  float sx[MAXN], sy[MAXN];
  float f = cam.f, big = 0;
  for (int i = 0; i < n; i++) {
    float k = f / p[i].z;
    sx[i] = p[i].x * k, sy[i] = -p[i].y * k;
    big = __builtin_fmaxf(big, __builtin_fmaxf(__builtin_fabsf(sx[i]), __builtin_fabsf(sy[i])));
  }
  if (big > GUARD) {
    /* far off the screen: cut at the guard band's sides */
    float g = GUARD / f;
    n = cut(p, n, b2, -1, 0, g, 0);
    n = n >= 3 ? cut(b2, n, b1, 1, 0, g, 0) : 0;
    n = n >= 3 ? cut(b1, n, b2, 0, -1, g, 0) : 0;
    n = n >= 3 ? cut(b2, n, b1, 0, 1, g, 0) : 0;
    if (n < 3) return;
    p = b1;
    for (int i = 0; i < n; i++) {
      float k = f / p[i].z;
      sx[i] = p[i].x * k, sy[i] = -p[i].y * k;
    }
  }
  float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, zsum = 0;
  for (int i = 0; i < n; i++) {
    sx[i] += cam.cx, sy[i] += cam.cy;
    x0 = __builtin_fminf(x0, sx[i]), x1 = __builtin_fmaxf(x1, sx[i]);
    y0 = __builtin_fminf(y0, sy[i]), y1 = __builtin_fmaxf(y1, sy[i]);
    zsum += p[i].z;
  }
  if (x1 < 0 || x0 >= SCREEN_W || y1 < 0 || y0 >= SCREEN_H) return;
  float area = 0;
  for (int i = 0, j = n - 1; i < n; j = i++) area += sx[j] * sy[i] - sx[i] * sy[j];
  if (area < 0.01f && !(flags & P_TWOSIDED && area < -0.01f)) return;
  /* the depth plane, by Newell's method (good for any convex polygon): depth = ZK (n . (xs, ys, 1)) / d */
  V3 nm = {0, 0, 0};
  for (int i = 0, j = n - 1; i < n; j = i++) {
    nm.x += (p[j].y - p[i].y) * (p[j].z + p[i].z);
    nm.y += (p[j].z - p[i].z) * (p[j].x + p[i].x);
    nm.z += (p[j].x - p[i].x) * (p[j].y + p[i].y);
  }
  float d = nm.x * p[0].x + nm.y * p[0].y + nm.z * p[0].z;
  if (d > -1e-6f && d < 1e-6f) return;   /* seen edge-on */
  Poly *q = &polys[npolys];
  float s = ZK / d;
  q->a = s * nm.x / f;
  q->b = -s * nm.y / f;
  q->c = s * (nm.z - nm.x * cam.cx / f + nm.y * cam.cy / f);
  if (flags & P_DECAL) q->c += 3;
  if (flags & P_DECAL2) q->c += 6;
  if (flags & P_DECAL3) q->c += 9;
  float zm = zsum / (float)n, zn = p[0].z;
  for (int i = 1; i < n; i++) zn = __builtin_fminf(zn, p[i].z);
  /* (its order: the logarithm of the mean, geometric, of its nearest and middle depths; the nearest first) */
  int key = 255 - (int)((lg2(zn) + lg2(zm) + 3.03f) * 12.5f);
  q->near = (uint8_t)(flags & P_LATE ? 0 : key < 1 ? 1 : key > 255 ? 255 : key);
  q->kind = (uint8_t)kind & 15;
  q->at = 0;
  if (kind == K_PERSP) {
    /* far off, a picture is only its average colour (color already holds it when kind comes back flat); one with
     * too many holes for that is drawn as itself however far it is, in the haze */
    const Texture *t = r_tex[color];
    if (t->clear && !avg && nuv >= MAXT) return;
    if ((!t->clear && (zm > r_haze1 * 0.6f || nuv >= MAXT)) || (avg && (zm > r_far || nuv >= MAXT))) {
      /* (the palette's first useful colour stands for it: the tool puts the average there; or the face's own) */
      uint16_t c = avg ? avg : t->pal[t->clear ? 1 : 0];
      uint32_t a8 = (uint32_t)(c >> 11) * 255 / 31 << 16 | (uint32_t)((c >> 5) & 63) * 255 / 63 << 8 | (uint32_t)(c & 31) * 255 / 31;
      color = r_565(r_mix888(a8, 0, 256 - alpha * 8 > 256 ? 0 : 256 - alpha * 8));
      kind = K_FLAT;
      q->kind = K_FLAT;
      alpha = 255;
      flags &= ~P_NOHAZE;
      if (zm > r_haze0) {
        float h = (zm - r_haze0) / (r_haze1 - r_haze0);
        uint32_t c8 = (uint32_t)(color >> 11) * 255 / 31 << 16 | (uint32_t)((color >> 5) & 63) * 255 / 63 << 8 | (uint32_t)(color & 31) * 255 / 31;
        color = r_565(r_mix888(c8, r_haze_rgb, h >= 1 ? 256 : (int)(h * 256)));
      }
    } else {
      /* u and v over the depth, as planes: the three corners spanning the most */
      int best = 1;
      float ba = 0;
      for (int i = 1; i + 1 < n; i++) {
        float ar = (sx[i] - sx[0]) * (sy[i + 1] - sy[0]) - (sx[i + 1] - sx[0]) * (sy[i] - sy[0]);
        if (ar < 0) ar = -ar;
        if (ar > ba) ba = ar, best = i;
      }
      float px[3] = {sx[0], sx[best], sx[best + 1]}, py[3] = {sy[0], sy[best], sy[best + 1]};
      const CV *c3[3] = {&p[0], &p[best], &p[best + 1]};
      float wu[3], wv[3];
      for (int i = 0; i < 3; i++) wu[i] = c3[i]->u * ZK / c3[i]->z, wv[i] = c3[i]->v * ZK / c3[i]->z;
      UV *u = &uvs[nuv];
      if (!fit(px, py, wu, &u->ua, &u->ub, &u->uc) || !fit(px, py, wv, &u->va, &u->vb, &u->vc)) return;
      q->at = (uint16_t)nuv++;
      /* (in the haze as the plain faces are: what shows of the picture over the haze's colour) */
      if (zm > r_haze0 && !(flags & P_NOHAZE)) {
        float h = (zm - r_haze0) / (r_haze1 - r_haze0);
        int show = h >= 1 ? 0 : 32 - (int)(h * 32);
        if (alpha > show) alpha = show;
      }
    }
  }
  if (kind == K_FLAT && !(flags & P_NOHAZE) && zm > r_haze0) {
    float h = (zm - r_haze0) / (r_haze1 - r_haze0);
    uint32_t c8 = (uint32_t)(color >> 11) * 255 / 31 << 16 | (uint32_t)((color >> 5) & 63) * 255 / 63 << 8 | (uint32_t)(color & 31) * 255 / 31;
    color = r_565(r_mix888(c8, r_haze_rgb, h >= 1 ? 256 : (int)(h * 256)));
  }
  q->color = color;
  q->alpha = (uint8_t)(kind == K_PERSP ? alpha : flags & P_ALPHA ? (alpha > 255 ? 255 : alpha < 0 ? 0 : alpha) : 255);
  q->v0 = (uint16_t)nverts, q->n = (uint8_t)n & 15;
  for (int i = 0; i < n; i++) pos[nverts + i] = (Pos){(int16_t)(sx[i] * SUB + 0.5f), (int16_t)(sy[i] * SUB + 0.5f)};
  if (kind == K_SHADE || kind == K_TEX) {
    q->at = (uint16_t)nattr;
    for (int i = 0; i < n; i++) {
      uint32_t l = (uint32_t)(p[i].s + 0.5f), u = (uint32_t)(p[i].u + 0.5f), v = (uint32_t)(p[i].v + 0.5f);
      attr[nattr + i] = (l > 255 ? 255 : l) | (u > 4095 ? 4095 : u) << 8 | (v > 4095 ? 4095 : v) << 20;
    }
    nattr += n;
  }
  int iy0 = y0 < 0 ? 0 : (int)(y0 + 0.5f), iy1 = y1 >= SCREEN_H ? SCREEN_H : (int)(y1 + 0.5f);
  if (iy0 >= iy1) return;
  q->y0 = (uint8_t)iy0, q->y1 = (uint8_t)iy1;
  nverts += n;
  if (q->alpha != 255 && kind != K_PERSP) nalpha++;
  order[npolys] = (uint16_t)npolys;
  npolys++;
}

void r_poly(const V3 *w, int n, uint32_t rgb, int flags, int alpha) {
  if (n < 3 || n > MAXN - 4) return;
  CV c[MAXN];
  int far = 0;
  for (int i = 0; i < n; i++) {
    V3 v = r_view(w[i]);
    c[i] = (CV){v.x, v.y, v.z, 0, 0, 0};
    far += v.z > FAR;
  }
  if (far == n) return;
  emit(c, n, K_FLAT, r_565(rgb), flags, alpha, 0);
}

void r_poly_tex(const V3 *w, const float *uv, int n, int tex, int light, int flags) { r_poly_tex_avg(w, uv, n, tex, light, flags, 0); }

void r_poly_tex_avg(const V3 *w, const float *uv, int n, int tex, int light, int flags, uint16_t avg) {
  if (n < 3 || n > MAXN - 4) return;
  CV c[MAXN];
  float zlo = FAR;
  for (int i = 0; i < n; i++) {
    V3 v = r_view(w[i]);
    c[i] = (CV){v.x, v.y, v.z, 0, uv[2 * i], uv[2 * i + 1]};
    zlo = __builtin_fminf(zlo, v.z);
  }
  if (zlo >= FAR) return;
  int l = light >> 3;
  emit(c, n, K_PERSP, (uint16_t)tex, flags, l > 32 ? 32 : l < 0 ? 0 : l, avg);
}

void r_mesh(const RV *v, int nv, const Tri *t, int nt, const uint16_t *pal, int tex) {
  for (int i = 0; i < nt; i++) {
    const RV *a = &v[t[i].a], *b = &v[t[i].b], *c = &v[t[i].c];
    CV p[3] = {{a->x, a->y, a->z, a->s, a->u, a->v}, {b->x, b->y, b->z, b->s, b->u, b->v}, {c->x, c->y, c->z, c->s, c->u, c->v}};
    /* (quick: a triangle turned away is left out before anything else) */
    if (a->z > NEAR && b->z > NEAR && c->z > NEAR) {
      float ax = a->x / a->z, ay = a->y / a->z, bx = b->x / b->z, by = b->y / b->z, cx = c->x / c->z, cy = c->y / c->z;
      if ((bx - ax) * (cy - ay) - (cx - ax) * (by - ay) >= 0) continue;
    }
    if (t[i].col == TEX_COL) emit(p, 3, K_TEX, (uint16_t)tex, 0, 255, 0);
    else emit(p, 3, K_SHADE, pal[t[i].col], 0, 255, 0);
  }
  (void)nv;
}

static V3 add3(V3 a, V3 b, V3 c, V3 d) { return (V3){a.x + b.x + c.x + d.x, a.y + b.y + c.y + d.y, a.z + b.z + c.z + d.z}; }
static V3 neg(V3 a) { return (V3){-a.x, -a.y, -a.z}; }
static V3 unit(V3 a) {
  float l = a.x * a.x + a.y * a.y + a.z * a.z;
  if (l <= 0) return a;
  float r = 1.0f / __builtin_sqrtf(l);
  return (V3){a.x * r, a.y * r, a.z * r};
}

void r_box(V3 c, V3 ax, V3 ay, V3 az, const uint32_t *rgb6, int skip) {
  V3 nx = neg(ax), ny = neg(ay), nz = neg(az);
  /* each face seen from outside, clockwise: its four corners as signs along x, y, z */
  static const int8_t faces[6][4][3] = {
    {{-1, 1, 1}, {1, 1, 1}, {1, 1, -1}, {-1, 1, -1}},        /* top */
    {{1, -1, 1}, {-1, -1, 1}, {-1, -1, -1}, {1, -1, -1}},    /* bottom */
    {{-1, 1, 1}, {-1, 1, -1}, {-1, -1, -1}, {-1, -1, 1}},    /* -x */
    {{1, 1, -1}, {1, 1, 1}, {1, -1, 1}, {1, -1, -1}},        /* +x */
    {{-1, 1, -1}, {1, 1, -1}, {1, -1, -1}, {-1, -1, -1}},    /* front, -z */
    {{1, 1, 1}, {-1, 1, 1}, {-1, -1, 1}, {1, -1, 1}},        /* back, +z */
  };
  const V3 normals[6] = {ay, ny, nx, ax, nz, az};
  for (int f = 0; f < 6; f++) {
    if (skip & 1 << f) continue;
    /* only the faces turned towards the camera */
    V3 nf = normals[f], fc = (V3){c.x + nf.x, c.y + nf.y, c.z + nf.z};
    if ((fc.x - cam.x) * nf.x + (fc.y - cam.y) * nf.y + (fc.z - cam.z) * nf.z >= 0) continue;
    V3 v[4];
    for (int k = 0; k < 4; k++) {
      const int8_t *s = faces[f][k];
      V3 x = s[0] > 0 ? ax : nx, y = s[1] > 0 ? ay : ny, z = s[2] > 0 ? az : nz;
      v[k] = add3(c, x, y, z);
    }
    r_poly(v, 4, r_shade(rgb6[f], unit(nf)), 0, 0);
  }
}

void r_cube(float x0, float y0, float z0, float x1, float y1, float z1, uint32_t rgb, int skip) {
  float hx = (x1 - x0) / 2, hy = (y1 - y0) / 2, hz = (z1 - z0) / 2;
  uint32_t c[6] = {rgb, rgb, rgb, rgb, rgb, rgb};
  r_box((V3){x0 + hx, y0 + hy, z0 + hz}, (V3){hx, 0, 0}, (V3){0, hy, 0}, (V3){0, 0, hz}, c, skip);
}

/* ---------------------------------------------------------------- drawing a band */
#ifdef HOST
uint32_t r_stat_texhole[64];
int r_show_holes;
uint32_t r_stat[4], r_stat_tex[64], r_stat_rows, r_stat_polys, r_stat_skips, r_stat_chunks, r_stat_written, r_stat_holes;   /* (pixels tried, by kind and texture: for measuring) */
#endif

/* texels in 16.16 (kept within reach: they repeat anyway) */
static inline int32_t fix16(float t) {
#if defined(__thumb2__) && !defined(HOST)
  /* (the calculator's conversion stops at the ends of the range by itself) */
  int32_t r;
  __asm__("vcvt.s32.f32 %[t], %[t], #16\n vmov %[r], %[t]" : [t] "+t"(t), [r] "=r"(r));
  return r;
#else
  return (int32_t)(__builtin_fminf(__builtin_fmaxf(t, -16000.0f), 16000.0f) * 65536.0f);
#endif
}

#if !NP_SOFT_FLOAT
/* an edge down one side of a polygon, for the rows [r0, r1) whose middles it crosses: its x at the row being drawn
 * (16.16) and down a row, its light and texture place likewise (shaded and textured meshes) */
typedef struct {
  int16_t r0, r1;
  int32_t x, dx;
  float s, ds, u, du, v, dv;
} Edge;

/* pixels [zp, ze) of a textured run (their colours at cp): where it lies in front, its texel, see-through where the
 * picture is, through the haze (light 32: none of it). WL, HL: the picture's sides, log2 */
__attribute__((always_inline)) static inline void tex_run(uint16_t *zp, const uint16_t *ze, uint16_t *cp, uint32_t z,
                                                          uint32_t da, uint32_t uu, uint32_t du, uint32_t vv, uint32_t dv,
                                                          const uint8_t *px, const uint16_t *pal, int mode, uint32_t sh,
                                                          int WL, int HL, int wl_, int hl_) {
  /* u and v in one word, so that the loop has the registers it needs: v's place in the picture in the top 16 bits (its
   * hl bits and their fraction), u's in the low 16; a step carries from u into v only as u comes round the picture,
   * and then by a 256th of a texel at most. The texel: v's bits times the width, and u's (u and v count the texels of
   * the full picture: sh more bits) */
  const uint32_t wl = (uint32_t)(WL ? WL : wl_), hl = (uint32_t)(WL ? HL : hl_);   /* (constants, but in persp_row00) */
  const uint32_t wm = (1u << wl) - 1, vs = 32 - hl, us = 16 - wl;
  uint32_t uv = (vv >> (hl + sh)) << 16 | ((uu >> (wl + sh)) & 0xFFFF),
           duv = ((dv >> (hl + sh)) << 16) + (uint32_t)((int32_t)du >> (wl + sh));
#define TEXEL ((uv >> vs) << wl | (uv >> us & wm))
#define PX(i) TEX_AT(px, i)
  /* (three loops: the plain one kept as short as can be) */
/* (EXTRA=-DSS_C_LOOPS: the C loops on the calculator too, to compare their pictures) */
#if defined(__thumb2__) && !defined(HOST) && !defined(SS_C_LOOPS)
  /* (on the calculator, the plain and see-through loops by hand: the texel's byte, its half by u's lowest bit, the
   * depth's halfword written with the colour's at their fixed distance) */
  if (WL && mode <= 1 && zp < ze) {
    int32_t co = (int32_t)((uintptr_t)cp - (uintptr_t)zp) - 2;
    uint32_t t0, t1, t2, four = 4;
    int32_t adu = (int32_t)du < 0 ? -(int32_t)du : (int32_t)du, adv = (int32_t)dv < 0 ? -(int32_t)dv : (int32_t)dv;
    if ((adu | adv) >> sh < 0x8000) {
      /* (a picture seen big, under half a texel a pixel: the texel's colour is kept while the texel is the same; see-
       * through, the hole's colour is 0, and no other is (tools/shrink.py)) */
      uint32_t mask = ((1u << HL) - 1) << (32 - HL) | ((1u << WL) - 1) << (16 - WL), last = ~0u;
      register uint32_t col __asm__("r0") = 0;
#define REP_PIX(A, B, C, D, SKIP)                              \
  A ": ldrh  %[t0], [%[zp]], #2\n"                             \
  "   lsr    %[t1], %[z], #16\n"                               \
  "   cmp    %[t1], %[t0]\n"                                   \
  "   bls    " C "f\n"                                         \
  "   and    %[t0], %[uv], %[mask]\n"                          \
  "   cmp    %[t0], %[last]\n"                                 \
  "   bne    " D "f\n"                                         \
  B ": " SKIP(C)                                               \
  "   strh   %[t1], [%[zp], #-2]\n"                            \
  "   strh   %[col], [%[zp], %[co]]\n"                         \
  C ": add   %[z], %[z], %[da]\n"                              \
  "   add    %[uv], %[uv], %[duv]\n"
#define REP_FETCH(D, B, FIX)                                   \
  D ": mov   %[last], %[t0]\n"                                 \
  "   ubfx   %[t0], %[uv], %[ub], %[uw]\n"                     \
  "   lsr    %[col], %[uv], %[vs]\n"                           \
  "   add    %[t0], %[t0], %[col], lsl %[wl1]\n"               \
  "   ldrb   %[t0], [%[px], %[t0]]\n"                          \
  "   lsls   %[col], %[uv], %[ns1]\n"                          \
  "   it     mi\n"                                             \
  "   lsrmi  %[t0], %[t0], #4\n"                               \
  "   and    %[t0], %[t0], #15\n"                              \
  "   ldrh   %[col], [%[pal], %[t0], lsl #1]\n"                \
  FIX                                                          \
  "   b      " B "b\n"
/* (two pixels a turn; an odd count starts at the second) */
#define REP_LOOP(SKIP, FIX)                                    \
  "   sub    %[t0], %[ze], %[zp]\n"                           \
  "   tst    %[t0], #2\n"                                      \
  "   bne    5f\n"                                             \
  REP_PIX("1", "2", "3", "4", SKIP)                            \
  REP_PIX("5", "6", "7", "8", SKIP)                            \
  "   cmp    %[zp], %[ze]\n"                                   \
  "   bne    1b\n"                                             \
  "   b      9f\n"                                             \
  REP_FETCH("4", "2", FIX)                                     \
  REP_FETCH("8", "6", FIX)                                     \
  "9:\n"
#define SKIP_NONE(L) ""
/* (see-through: the texel's index found 0 (ands) is a hole. Its pixels are passed over without their depths, only
 * watching for the next texel; a texel drawn goes back to the loop above, from its pixel) */
#define HOLE_FETCH                                             \
  "   ubfx   %[t0], %[uv], %[ub], %[uw]\n"                     \
  "   lsr    %[col], %[uv], %[vs]\n"                           \
  "   add    %[t0], %[t0], %[col], lsl %[wl1]\n"               \
  "   ldrb   %[t0], [%[px], %[t0]]\n"                          \
  "   lsls   %[col], %[uv], %[ns1]\n"                          \
  "   it     mi\n"                                             \
  "   lsrmi  %[t0], %[t0], #4\n"                               \
  "   ands   %[t0], %[t0], #15\n"                              \
  "   ldrh   %[col], [%[pal], %[t0], lsl #1]\n"
#define REP_LOOP_HOLES                                         \
  "   b      30f\n"                                            \
  "10: sub   %[t0], %[ze], %[zp]\n"                            \
  "   tst    %[t0], #2\n"                                      \
  "   bne    5f\n"                                             \
  REP_PIX("1", "2", "3", "4", SKIP_NONE)                       \
  REP_PIX("5", "6", "7", "8", SKIP_NONE)                       \
  "   cmp    %[zp], %[ze]\n"                                   \
  "   bne    1b\n"                                             \
  "   b      9f\n"                                             \
  "4: mov    %[last], %[t0]\n"                                 \
  HOLE_FETCH                                                   \
  "   bne    2b\n"                                             \
  "   b      40f\n"                                            \
  "8: mov    %[last], %[t0]\n"                                 \
  HOLE_FETCH                                                   \
  "   bne    6b\n"                                             \
  "40: add   %[z], %[z], %[da]\n"                              \
  "   add    %[uv], %[uv], %[duv]\n"                           \
  "   cmp    %[zp], %[ze]\n"                                   \
  "   beq    9f\n"                                             \
  "30: and   %[t0], %[uv], %[mask]\n"                          \
  "   cmp    %[t0], %[last]\n"                                 \
  "   bne    35f\n"                                            \
  "31: add   %[zp], %[zp], #2\n"                               \
  "   add    %[z], %[z], %[da]\n"                              \
  "   add    %[uv], %[uv], %[duv]\n"                           \
  "   cmp    %[zp], %[ze]\n"                                   \
  "   bne    30b\n"                                            \
  "   b      9f\n"                                             \
  "35: mov   %[last], %[t0]\n"                                 \
  HOLE_FETCH                                                   \
  "   beq    31b\n"                                            \
  "   b      10b\n"                                            \
  "9:\n"
      if (mode == 0)
        __asm__ volatile(REP_LOOP(SKIP_NONE, "")
                         : [zp] "+r"(zp), [z] "+r"(z), [uv] "+r"(uv), [t0] "=&r"(t0), [t1] "=&r"(t1), [col] "+l"(col),
                           [last] "+r"(last)
                         : [ze] "r"(ze), [da] "r"(da), [duv] "r"(duv), [px] "r"(px), [pal] "r"(pal), [mask] "r"(mask),
                           [co] "r"(co), [ub] "i"(17 - WL), [uw] "i"(WL - 1), [vs] "i"(32 - HL), [wl1] "i"(WL - 1),
                           [ns1] "i"(15 + WL)
                         : "cc", "memory");
      else
        __asm__ volatile(REP_LOOP_HOLES
                         : [zp] "+r"(zp), [z] "+r"(z), [uv] "+r"(uv), [t0] "=&r"(t0), [t1] "=&r"(t1), [col] "+l"(col),
                           [last] "+r"(last)
                         : [ze] "r"(ze), [da] "r"(da), [duv] "r"(duv), [px] "r"(px), [pal] "r"(pal), [mask] "r"(mask),
                           [co] "r"(co), [ub] "i"(17 - WL), [uw] "i"(WL - 1), [vs] "i"(32 - HL), [wl1] "i"(WL - 1),
                           [ns1] "i"(15 + WL)
                         : "cc", "memory");
#undef REP_LOOP
#undef REP_PIX
#undef REP_FETCH
#undef SKIP_NONE
#undef HOLE_FETCH
#undef REP_LOOP_HOLES
      return;
    }
    if (mode == 0)
      __asm__ volatile(
          "1: ldrh   %[t0], [%[zp]], #2\n"
          "   lsr    %[t1], %[z], #16\n"
          "   cmp    %[t1], %[t0]\n"
          "   bls    2f\n"
          "   ubfx   %[t0], %[uv], %[ub], %[uw]\n"
          "   lsr    %[t2], %[uv], %[vs]\n"
          "   add    %[t0], %[t0], %[t2], lsl %[wl1]\n"
          "   ldrb   %[t0], [%[px], %[t0]]\n"
          "   and    %[t2], %[four], %[uv], lsr %[ns]\n"
          "   lsr    %[t0], %[t0], %[t2]\n"
          "   and    %[t0], %[t0], #15\n"
          "   ldrh   %[t0], [%[pal], %[t0], lsl #1]\n"
          "   strh   %[t1], [%[zp], #-2]\n"
          "   strh   %[t0], [%[zp], %[co]]\n"
          "2: add    %[z], %[z], %[da]\n"
          "   add    %[uv], %[uv], %[duv]\n"
          "   cmp    %[zp], %[ze]\n"
          "   bne    1b\n"
          : [zp] "+r"(zp), [z] "+r"(z), [uv] "+r"(uv), [t0] "=&r"(t0), [t1] "=&r"(t1), [t2] "=&r"(t2)
          : [ze] "r"(ze), [da] "r"(da), [duv] "r"(duv), [px] "r"(px), [pal] "r"(pal), [four] "r"(four), [co] "r"(co),
            [ub] "i"(17 - WL), [uw] "i"(WL - 1), [vs] "i"(32 - HL), [wl1] "i"(WL - 1), [ns] "i"(14 - WL)
          : "cc", "memory");
    else
      __asm__ volatile(
          "1: ldrh   %[t0], [%[zp]], #2\n"
          "   lsr    %[t1], %[z], #16\n"
          "   cmp    %[t1], %[t0]\n"
          "   bls    2f\n"
          "   ubfx   %[t0], %[uv], %[ub], %[uw]\n"
          "   lsr    %[t2], %[uv], %[vs]\n"
          "   add    %[t0], %[t0], %[t2], lsl %[wl1]\n"
          "   ldrb   %[t0], [%[px], %[t0]]\n"
          "   and    %[t2], %[four], %[uv], lsr %[ns]\n"
          "   lsr    %[t0], %[t0], %[t2]\n"
          "   ands   %[t0], %[t0], #15\n"
          "   beq    2f\n"
          "   ldrh   %[t0], [%[pal], %[t0], lsl #1]\n"
          "   strh   %[t1], [%[zp], #-2]\n"
          "   strh   %[t0], [%[zp], %[co]]\n"
          "2: add    %[z], %[z], %[da]\n"
          "   add    %[uv], %[uv], %[duv]\n"
          "   cmp    %[zp], %[ze]\n"
          "   bne    1b\n"
          : [zp] "+r"(zp), [z] "+r"(z), [uv] "+r"(uv), [t0] "=&r"(t0), [t1] "=&r"(t1), [t2] "=&r"(t2)
          : [ze] "r"(ze), [da] "r"(da), [duv] "r"(duv), [px] "r"(px), [pal] "r"(pal), [four] "r"(four), [co] "r"(co),
            [ub] "i"(17 - WL), [uw] "i"(WL - 1), [vs] "i"(32 - HL), [wl1] "i"(WL - 1), [ns] "i"(14 - WL)
          : "cc", "memory");
    return;
  }
#endif
  if (mode == 0) {
    for (; zp < ze; zp++, cp++, z += da, uv += duv) {
      uint16_t d = (uint16_t)(z >> 16);
      if (d > *zp) {
        uint32_t i = TEXEL;
        *zp = d, *cp = pal[PX(i)];
      }
    }
  } else if (mode == 1) {
    for (; zp < ze; zp++, cp++, z += da, uv += duv) {
      uint16_t d = (uint16_t)(z >> 16);
      if (d <= *zp) continue;
      uint32_t i = TEXEL, t = PX(i);
      if (t) *zp = d, *cp = pal[t];
#ifdef HOST
      if (t) r_stat_written++;
      else {
        r_stat_holes++;
        if (r_show_holes) *cp = 0xF81F;
      }
#endif
    }
  } else {
    int light = mode >> 2, clear = mode & 2;
    for (; zp < ze; zp++, cp++, z += da, uv += duv) {
      uint16_t d = (uint16_t)(z >> 16);
      if (d <= *zp) continue;
      uint32_t i = TEXEL, t = PX(i);
      if (clear && !t) continue;
      *zp = d, *cp = r_mix565(hz, pal[t], light);
    }
  }
#undef TEXEL
#undef PX
}

#if defined(__ARM_FEATURE_SIMD32) && !defined(HOST)
#include <arm_acle.h>
/* the depths [w, we) (whole words) all at or above zz's (its two halves the same): what lies at zz is hidden there */
__attribute__((always_inline)) static inline bool hidden(const uint16_t *w16, const uint16_t *we16, uint32_t zz) {
  const uint32_t *w = (const uint32_t *)(const void *)w16, *we = (const uint32_t *)(const void *)we16;
  uint32_t acc = 0;
  for (; w + 3 < we; w += 4) {
    acc |= (__uqsub16(zz, w[0]) | __uqsub16(zz, w[1])) | (__uqsub16(zz, w[2]) | __uqsub16(zz, w[3]));
    if (acc) return false;
  }
  for (; w < we; w++) acc |= __uqsub16(zz, w[0]);
  return !acc;
}
#endif

/* a textured face in perspective: its planes across and down, its picture, how it is drawn */
typedef struct {
  float a, b, ua, ub, va, vb;
  const uint8_t *px;
  const uint16_t *pal;
  int mode;            /* 0 plain, 1 see-through, else light << 2 | see-through << 1 */
  uint32_t sh;
  int wl, hl;
  int cs;              /* u and v exactly every 2^cs pixels */
  float aN, uaN, vaN;  /* the planes over that */
} Persp;

/* each side's edge at the row being drawn, and its last */
typedef struct {
  Edge *L, *R, *Le, *Re;
} Sides;
static inline void step_attr(Edge *E) { E->s += E->ds, E->u += E->du, E->v += E->dv; }

/* row y's pixels [*x0, *x1) between the sides, false where there are none; the edges go on down a row. The edges
 * there in *A (the left one) and *B */
__attribute__((always_inline)) static inline bool span(Sides *S, int y, int *x0, int *x1, int32_t *xl, int32_t *xr,
                                                       Edge **A, Edge **B) {
  Edge *L = S->L, *R = S->R;
  while (L < S->Le && y >= L->r1) L++;
  while (R < S->Re && y >= R->r1) R++;
  S->L = L, S->R = R;
  bool lin = y >= L->r0 && y < L->r1, rin = y >= R->r0 && y < R->r1;
  int32_t a = L->x, b = R->x;
  if (lin) L->x += L->dx;
  if (rin) R->x += R->dx;
  if (!lin || !rin) return false;
  *A = L, *B = R;
  if (a > b) {
    int32_t t = a;
    a = b, b = t;
    *A = R, *B = L;
  }
  int p = (a + 32768) >> 16, q = (b + 32768) >> 16;
  if (p < 0) p = 0;
  if (q > SCREEN_W) q = SCREEN_W;
  *x0 = p, *x1 = q, *xl = a, *xr = b;
  return p < q;
}

#ifdef HOST
static void row_stats(int kind, int color, int y, int x0, int x1, uint32_t z, uint32_t da, const uint16_t *zb) {
  (void)z, (void)da, (void)zb;
  r_stat_rows++;
  r_stat[kind] += (uint32_t)(x1 - x0);
  if (kind == K_PERSP && color >= 0) r_stat_tex[color] += (uint32_t)(x1 - x0);
  for (int x = x0; x < x1; x++) r_heat[y * SCREEN_W + x]++;
}
#endif

/* the rows [ya, yb) of a textured face in perspective, its planes rz, ru, rv at x = 0 on row ya. u and v exactly
 * every 16 pixels, straight lines between (every 32 or 64 on a row along which the depth hardly changes: seen face
 * on); a run all behind what is drawn is passed over without its texture places */
__attribute__((always_inline)) static inline void persp_poly(Sides *S, int ya, int yb, float rz, float ru, float rv,
                                                             uint32_t da, const Persp *P, int WL, int HL) {
  const float a = P->a, ua = P->ua, va = P->va;
  for (int y = ya; y < yb; y++, rz += P->b, ru += P->ub, rv += P->vb) {
    int x, x1;
    int32_t xl, xr;
    Edge *A, *B;
    if (!span(S, y, &x, &x1, &xl, &xr, &A, &B)) continue;
    float fx = (float)x;
    float qz = rz + a * fx, qu = ru + ua * fx, qv = rv + va * fx;
    uint32_t z = (uint32_t)(__builtin_fminf(__builtin_fmaxf(qz, 0.0f), 65535.0f) * 65536.0f);
    uint16_t *zb = zbuf + (y - r_y0) * SCREEN_W, *cb = r_col + (y - r_y0) * SCREEN_W;
#ifdef HOST
    row_stats(K_PERSP, -1, y, x, x1, z, da, zb);
#endif
    const int cs = P->cs, cn = 1 << cs;
    const float aN = P->aN, uaN = P->uaN, vaN = P->vaN;
    int32_t u = 0, v = 0;
    bool known = false;   /* u and v are those at x */
    while (x < x1) {
      int n = x1 - x < cn ? x1 - x : cn;
      uint16_t *zp = zb + x, *ze = zp + n;
      float qz2, qu2, qv2;
      if (n == cn) qz2 = qz + aN, qu2 = qu + uaN, qv2 = qv + vaN;
      else {
        float fm = (float)n;
        qz2 = qz + a * fm, qu2 = qu + ua * fm, qv2 = qv + va * fm;
      }
      /* (any pixel in front? the run starts at the first one) */
      uint32_t zt = z;
      uint16_t *zq = zp;
#if defined(__ARM_FEATURE_SIMD32) && !defined(HOST)
      /* (the first one behind: are they all? two depths a word against the run's nearest) */
      if ((uint16_t)(zt >> 16) <= *zq && n > 4) {
        uint32_t zl = z + da * (uint32_t)(n - 1), zz = (((int32_t)da >= 0 ? zl : z) >> 16) * 0x10001u;
        if (hidden(zb + (x & ~1), zb + ((x + n + 1) & ~1), zz)) zq = ze, zt = z + da * (uint32_t)n;
      }
      if (zq < ze)
#endif
        do {
          if ((uint16_t)(zt >> 16) > *zq) break;
          zt += da;
        } while (++zq < ze);
#ifdef HOST
      r_stat_chunks++;
#endif
      if (zq == ze) {
#ifdef HOST
        r_stat_skips++;
#endif
        z = zt, x += n;
        qz = qz2, qu = qu2, qv = qv2;
        known = false;
        continue;
      }
      if (!known) {
        float iz = 1 / __builtin_fmaxf(qz, 1.0f);
        u = fix16(qu * iz), v = fix16(qv * iz);
      }
      float iz2 = 1 / __builtin_fmaxf(qz2, 1.0f);
      int32_t u2 = fix16(qu2 * iz2), v2 = fix16(qv2 * iz2);
      uint32_t du, dv;
      if (n == cn) du = (uint32_t)((u2 - u) >> cs), dv = (uint32_t)((v2 - v) >> cs);
      else du = (uint32_t)((u2 - u) / n), dv = (uint32_t)((v2 - v) / n);
      uint32_t k = (uint32_t)(zq - zp);
      tex_run(zq, ze, cb + x + k, zt, da, (uint32_t)u + du * k, du, (uint32_t)v + dv * k, dv, P->px, P->pal, P->mode,
              P->sh, WL, HL, P->wl, P->hl);
      z += da * (uint32_t)n, x += n;
      qz = qz2, qu = qu2, qv = qv2, u = u2, v = v2;
      known = true;
    }
  }
}
typedef void (*PerspPoly)(Sides *, int, int, float, float, float, uint32_t, const Persp *);
/* (each its own function: the run's loop has the registers to itself) */
#define PERSP_POLY(WL, HL)                                                                                          \
  __attribute__((noinline)) static void persp_poly##WL##HL(Sides *S, int ya, int yb, float rz, float ru, float rv, \
                                                           uint32_t da, const Persp *P) {                          \
    persp_poly(S, ya, yb, rz, ru, rv, da, P, WL, HL);                                                               \
  }
PERSP_POLY(5, 6)   /* (the streets) */
PERSP_POLY(5, 5)   /* (the wagons) */
PERSP_POLY(6, 6)   /* (the elevated line, the tunnel) */
PERSP_POLY(7, 6)   /* (the trains' heads, the barriers) */
PERSP_POLY(0, 0)   /* (any other: its own sides) */
static PerspPoly persp_poly_of(const Texture *tx) {
  int s = tx->wl << 4 | tx->hl;
  return s == 0x56 ? persp_poly56 : s == 0x55 ? persp_poly55 : s == 0x66 ? persp_poly66 : s == 0x76 ? persp_poly76 : persp_poly00;
}

static void raster(const Poly *q) {
  int ya = q->y0 > r_y0 ? q->y0 : r_y0, yb = q->y1 < r_y1 ? q->y1 : r_y1;
  if (ya >= yb) return;
  const Pos *pp = pos + q->v0;
  const Attr *at = q->kind == K_SHADE || q->kind == K_TEX ? attr + q->at : NULL;
  int n = q->n;
#if defined(__ARM_FEATURE_SIMD32) && !defined(HOST)
  /* (an opaque face wholly behind what is drawn over its box in the band, at its box's nearest: passed over) */
  if (q->alpha == 255 || q->kind == K_PERSP) {
    int xa = pp[0].x, xb = xa;
    for (int i = 1; i < n; i++) xa = pp[i].x < xa ? pp[i].x : xa, xb = pp[i].x > xb ? pp[i].x : xb;
    xa = (xa >> 3) - 1, xb = (xb >> 3) + 2;
    if (xa < 0) xa = 0;
    if (xb > SCREEN_W) xb = SCREEN_W;
    float fa = (float)xa, fb = (float)xb, f0 = q->b * (float)ya + q->c, f1 = q->b * (float)yb + q->c;
    float d = __builtin_fmaxf(__builtin_fmaxf(q->a * fa + f0, q->a * fb + f0), __builtin_fmaxf(q->a * fa + f1, q->a * fb + f1));
    if (xa < xb && d < 65535) {
      uint32_t zz = ((uint32_t)(int32_t)(d < 0 ? 0 : d) + 1) * 0x10001u;
      int y = ya;
      const uint16_t *zr = zbuf + (ya - r_y0) * SCREEN_W;
      for (; y < yb; y++, zr += SCREEN_W)
        if (!hidden(zr + (xa & ~1), zr + ((xb + 1) & ~1), zz)) break;
      if (y == yb) return;
    }
  }
#endif
  /* the edges of each side (a convex polygon has a left side and a right side from its top to its bottom; which
   * way it turns tells which edges go down which side), each side's from the top; an edge covers the rows whose
   * middles (8 y + 4 eighths) are in [its top, its bottom) */
  int32_t area = 0;
  for (int i = 0, j = n - 1; i < n; j = i++) area += (int32_t)pp[j].x * pp[i].y - (int32_t)pp[i].x * pp[j].y;
  Edge e[2][MAXN];
  int ne[2] = {0, 0};
  for (int i = 0, j = n - 1; i < n; j = i++) {
    int ay = pp[j].y, by = pp[i].y;
    if (ay == by) continue;
    int ka = j, kb = i;
    bool down = by > ay;
    if (!down) {
      int t = ay;
      ay = by, by = t;
      ka = i, kb = j;
    }
    int r0 = (ay + 3) >> 3, r1 = (by + 3) >> 3;
    if (r0 >= r1 || r1 <= ya || r0 >= yb) continue;
    int side = (down == (area > 0)) ? 1 : 0;   /* 1: right */
    /* (kept in order from the top) */
    int k = ne[side]++;
    while (k > 0 && e[side][k - 1].r0 > r0) e[side][k] = e[side][k - 1], k--;
    Edge *E = &e[side][k];
    E->r0 = (int16_t)r0, E->r1 = (int16_t)r1;
    /* (from the first row of it in the band) */
    int rs = r0 > ya ? r0 : ya;
    float h = 1.0f / (float)(by - ay), t = (float)(rs * 8 + 4 - ay) * h, xa = pp[ka].x, k8 = (float)(pp[kb].x - pp[ka].x);
    E->x = (int32_t)((xa + k8 * t) * 8192.0f);
    E->dx = (int32_t)__builtin_fminf(__builtin_fmaxf(k8 * h * 65536.0f, -1e9f), 1e9f);
    if (at) {
      float sa = (float)(at[ka] & 255), sb = (float)(at[kb] & 255);
      float ua = (float)(at[ka] >> 8 & 4095), ub = (float)(at[kb] >> 8 & 4095);
      float va = (float)(at[ka] >> 20), vb = (float)(at[kb] >> 20);
      float h8 = 8 * h;
      E->s = sa + (sb - sa) * t, E->ds = (sb - sa) * h8;
      E->u = ua + (ub - ua) * t, E->du = (ub - ua) * h8;
      E->v = va + (vb - va) * t, E->dv = (vb - va) * h8;
    }
  }
  if (!ne[0] || !ne[1]) return;
#ifdef HOST
  r_stat_polys++;
#endif
  uint16_t col = q->color;
  int kind = q->kind;
  const Texture *tx = kind == K_TEX || kind == K_PERSP ? r_tex[q->color] : NULL;
  int alpha = q->alpha >> 3;
  float qa = __builtin_fminf(__builtin_fmaxf(q->a, -30000.0f), 30000.0f);   /* (seen nearly edge-on) */
  uint32_t da = (uint32_t)(int32_t)(qa * 65536.0f);
  /* the planes at the band's first row's middle, at x = 0.5 */
  float yc = (float)ya + 0.5f;
  float rz = q->a * 0.5f + q->b * yc + q->c;
  Sides S = {e[0], e[1], e[0] + ne[0] - 1, e[1] + ne[1] - 1};
  if (kind == K_PERSP) {
    const UV *w = &uvs[q->at];
    Persp P = {q->a, q->b, w->ua, w->ub, w->va, w->vb, tx->px, tx->pal, 0, tx->sh, tx->wl, tx->hl, 4, 0, 0, 0};
    int light = q->alpha;
    P.mode = light >= 32 ? tx->clear : light << 2 | tx->clear << 1 | 2;
    /* (every 32 or 64 pixels where the depth hardly changes along a row, seen face on: at its corners' nearest) */
    float qm = 65535;
    for (int i = 0; i < n; i++) qm = __builtin_fminf(qm, q->a * (pp[i].x * (1 / SUB)) + q->b * (pp[i].y * (1 / SUB)) + q->c);
    float aa = __builtin_fabsf(q->a);
    P.cs = aa * 4096 < qm ? 6 : aa * 2048 < qm ? 5 : 4;
    float fn = (float)(1 << P.cs);
    P.aN = q->a * fn, P.uaN = w->ua * fn, P.vaN = w->va * fn;
    persp_poly_of(tx)(&S, ya, yb, rz, w->ua * 0.5f + w->ub * yc + w->uc, w->va * 0.5f + w->vb * yc + w->vc, da, &P);
    return;
  }
  for (int y = ya; y < yb; y++, rz += q->b) {
    int x0, x1;
    int32_t xl, xr;
    Edge *A, *B;
    bool row = span(&S, y, &x0, &x1, &xl, &xr, &A, &B);
    if (!row) {
      /* (the light and texture places go on down too) */
      if (at) {
        if (y >= S.L->r0 && y < S.L->r1) step_attr(S.L);
        if (y >= S.R->r0 && y < S.R->r1) step_attr(S.R);
      }
      continue;
    }
    float fx = (float)x0;
    float zf = rz + q->a * fx;
    uint32_t z = (uint32_t)(__builtin_fminf(__builtin_fmaxf(zf, 0.0f), 65535.0f) * 65536.0f);
    uint16_t *zb = zbuf + (y - r_y0) * SCREEN_W, *cb = r_col + (y - r_y0) * SCREEN_W;
#ifdef HOST
    row_stats(kind, q->color, y, x0, x1, z, da, zb);
#endif
    if (kind == K_FLAT) {
      if (alpha >= 31) {
        for (int x = x0; x < x1; x++, z += da) {
          uint16_t zz = (uint16_t)(z >> 16);
          if (zz > zb[x]) zb[x] = zz, cb[x] = col;
        }
      } else {
        for (int x = x0; x < x1; x++, z += da)
          if ((uint16_t)(z >> 16) > zb[x]) cb[x] = r_mix565(cb[x], col, alpha);
      }
      continue;
    }
    /* shaded, and maybe textured: the light and the texture place from the edges, across */
    float xlf = (float)xl * (1 / 65536.0f), xrf = (float)xr * (1 / 65536.0f);
    float sl = A->s, sr = B->s, span_ = xrf - xlf > 0.01f ? 1 / (xrf - xlf) : 0;
    float off = fx + 0.5f - xlf;
    float dsx = (sr - sl) * span_;
    int32_t s = (int32_t)((sl + dsx * off) * 65536.0f), ds = (int32_t)(dsx * 65536.0f);
    if (kind == K_SHADE) {
      for (int x = x0; x < x1; x++, z += da, s += ds) {
        uint16_t zz = (uint16_t)(z >> 16);
        if (zz <= zb[x]) continue;
        int k = s >> 19;   /* 0..255 to 0..32 */
        zb[x] = zz, cb[x] = k >= 32 ? col : r_mix565(0, col, k < 0 ? 0 : k);
      }
    } else {
      float ul = A->u, ur = B->u, vl = A->v, vr = B->v;
      float dux = (ur - ul) * span_, dvx = (vr - vl) * span_;
      /* (texture places are in 1/4 texels) */
      int32_t u = (int32_t)((ul + dux * off) * 16384.0f), du = (int32_t)(dux * 16384.0f);
      int32_t v = (int32_t)((vl + dvx * off) * 16384.0f), dv = (int32_t)(dvx * 16384.0f);
      uint32_t wm = (1u << tx->wl) - 1, hm = (1u << tx->hl) - 1, ts = 16u + tx->sh;
      int wl = tx->wl, clear = tx->clear;
      for (int x = x0; x < x1; x++, z += da, s += ds, u += du, v += dv) {
        uint16_t zz = (uint16_t)(z >> 16);
        if (zz <= zb[x]) continue;
        uint32_t i = (((uint32_t)v >> ts) & hm) << wl | (((uint32_t)u >> ts) & wm), t = TEX_AT(tx->px, i);
        if (clear && !t) continue;
        int k = s >> 19;
        uint16_t c = tx->pal[t];
        zb[x] = zz, cb[x] = k >= 32 ? c : r_mix565(0, c, k < 0 ? 0 : k);
      }
    }
    step_attr(S.L), step_attr(S.R);
  }
}
#endif

#if NP_SOFT_FLOAT
/* pixels [zp, ze) of a textured run (their colours at cp): where it lies in front, its texel, see-through where the
 * picture is, through the haze (light 32: none of it). WL, HL: the picture's sides, log2, when they are known here (0:
 * the picture's own). Returns the depth after the run */
__attribute__((always_inline)) static inline uint32_t tex_run(uint16_t *zp, const uint16_t *ze, uint16_t *cp, uint32_t z,
                                                              uint32_t da, uint32_t uu, uint32_t du, uint32_t vv, uint32_t dv,
                                                              const Texture *tx, int light, int WL, int HL) {
  const uint8_t *px = tx->px;
  const uint16_t *pal = tx->pal;
  bool clear = tx->clear;
  /* u and v in one word, so that the loop has the registers it needs: v's place in the picture in the top 16 bits (its
   * hl bits and their fraction), u's in the low 16; a step carries from u into v only as u comes round the picture,
   * and then by a 256th of a texel at most. The texel: v's bits times the width, and u's (u and v count the texels of
   * the full picture: sh more bits) */
  uint32_t wl = WL ? (uint32_t)WL : tx->wl, hl = WL ? (uint32_t)HL : tx->hl, sh = tx->sh;
  uint32_t wm = (1u << wl) - 1, vs = 32 - hl, us = 16 - wl;
  uint32_t uv = (vv >> (hl + sh)) << 16 | ((uu >> (wl + sh)) & 0xFFFF),
           duv = ((dv >> (hl + sh)) << 16) + (uint32_t)((int32_t)du >> (wl + sh));
#define TEXEL ((uv >> vs) << wl | (uv >> us & wm))
#define PX(i) TEX_AT(px, i)
  /* (three loops: the plain one kept as short as can be) */
  if (light >= 32 && !clear) {
    for (; zp < ze; zp++, cp++, z += da, uv += duv) {
      uint16_t d = (uint16_t)(z >> 16);
      if (d > *zp) {
        uint32_t i = TEXEL;
        *zp = d, *cp = pal[PX(i)];
      }
    }
  } else if (light >= 32) {
    for (; zp < ze; zp++, cp++, z += da, uv += duv) {
      uint16_t d = (uint16_t)(z >> 16);
      if (d <= *zp) continue;
      uint32_t i = TEXEL, t = PX(i);
      if (t) *zp = d, *cp = pal[t];
#ifdef HOST
      if (t) r_stat_written++;
      else {
        r_stat_holes++;
        extern int r_show_holes;
        if (r_show_holes) *cp = 0xF81F;
      }
#endif
    }
  } else {
    for (; zp < ze; zp++, cp++, z += da, uv += duv) {
      uint16_t d = (uint16_t)(z >> 16);
      if (d <= *zp) continue;
      uint32_t i = TEXEL, t = PX(i);
      if (clear && !t) continue;
      *zp = d, *cp = r_mix565(hz, pal[t], light);
    }
  }
#undef TEXEL
#undef PX
  return z;
}

/* (each its own function: the run's loop has the registers to itself) */
#define TEX_RUN(name, WL, HL)                                                                                          \
  __attribute__((noinline)) static uint32_t name(uint16_t *zp, const uint16_t *ze, uint16_t *cp, uint32_t z, uint32_t da, \
                                                 uint32_t uu, uint32_t du, uint32_t vv, uint32_t dv, const Texture *tx,  \
                                                 int light) {                                                             \
    return tex_run(zp, ze, cp, z, da, uu, du, vv, dv, tx, light, WL, HL);                                              \
  }
TEX_RUN(tex_run56, 5, 6)   /* (the streets) */
TEX_RUN(tex_run55, 5, 5)   /* (the wagons) */
TEX_RUN(tex_run66, 6, 6)   /* (the elevated line, the stations, the tunnel) */
TEX_RUN(tex_run76, 7, 6)   /* (the trains' heads, the barriers) */
TEX_RUN(tex_run0, 0, 0)
/* the run's function for a picture */
static uint32_t (*tex_run_of(const Texture *tx))(uint16_t *, const uint16_t *, uint16_t *, uint32_t, uint32_t, uint32_t,
                                                  uint32_t, uint32_t, uint32_t, const Texture *, int) {
  int s = tx->wl << 4 | tx->hl;
  return s == 0x56 ? tex_run56 : s == 0x55 ? tex_run55 : s == 0x66 ? tex_run66 : s == 0x76 ? tex_run76 : tex_run0;
}
#endif

#if NP_SOFT_FLOAT
/* ---------------------------------------------------------------- the same in integers
 * (calculators without a floating-point unit: a polygon's planes read once a band into 16.16, its edges and their
 * light and texture places stepped exactly from the corners, the perspective's divisions a reciprocal) */

/* an edge from (xa, ya) down to (xb, yb), in 1/8 pixels, with its light and texture places at the top and their
 * changes down it */
typedef struct {
  int32_t ya, yb, xa, dx, r, sh;
  int32_t s, ds, u, du, v, dv;
} EdgeI;
static void edge_i(EdgeI *E, int xa, int ya, int xb, int yb) {
  uint32_t d = (uint32_t)(yb - ya);
  int s = __builtin_clz(d);
  E->ya = ya, E->yb = yb, E->xa = xa, E->dx = xb - xa, E->r = fx_rcp(d << s), E->sh = 49 - s;
}
/* its x at a row's middle Y: 1/8 pixels with 12 more bits */
static inline int32_t edge_x(const EdgeI *E, int32_t Y) {
  return (E->xa << 12) + (int32_t)((int64_t)((Y - E->ya) * E->dx) * E->r >> E->sh);
}
/* a value going from a at its top by da down it, at Y: 16.16 */
static inline int32_t edge_v(const EdgeI *E, int32_t a, int32_t da, int32_t Y) {
  return (a << 16) + (int32_t)((int64_t)((Y - E->ya) * da) * E->r >> (E->sh - 4));
}
static inline int32_t tex16(int64_t t) {
  return t > (int64_t)16000 << 16 ? 16000 << 16 : t < -((int64_t)16000 << 16) ? -(16000 << 16) : (int32_t)t;
}
/* u = qu / qz and v = qv / qz, as raster finds them (qz under 1 counts as 1) */
static inline void persp(int64_t qz, int64_t qu, int64_t qv, int32_t *u, int32_t *v) {
  if (qz <= 65536) {
    *u = tex16(qu), *v = tex16(qv);
    return;
  }
  uint32_t d = qz >= (int64_t)1 << 32 ? 0xFFFFFFFFu : (uint32_t)qz;
  int s = __builtin_clz(d);
  int32_t r = fx_rcp(d << s);
  *u = tex16((int64_t)fx_sat32(qu >> 16) * r >> (29 - s));
  *v = tex16((int64_t)fx_sat32(qv >> 16) * r >> (29 - s));
}

static void raster_fx(const Poly *q) {
  int ya = q->y0 > r_y0 ? q->y0 : r_y0, yb = q->y1 < r_y1 ? q->y1 : r_y1;
  if (ya >= yb) return;
  const Pos *pp = pos + q->v0;
  const Attr *at = q->kind == K_SHADE || q->kind == K_TEX ? attr + q->at : NULL;
  int n = q->n;
  int64_t area = 0;
  for (int i = 0, j = n - 1; i < n; j = i++) area += (int64_t)pp[j].x * pp[i].y - (int64_t)pp[i].x * pp[j].y;
  EdgeI e[2][MAXN];
  int ne[2] = {0, 0};
  for (int i = 0, j = n - 1; i < n; j = i++) {
    int ay = pp[j].y, by = pp[i].y;
    if (ay == by) continue;
    int ka = j, kb = i;
    bool down = by > ay;
    if (!down) {
      int t = ay;
      ay = by, by = t;
      ka = i, kb = j;
    }
    if (by <= ya * 8 || ay >= yb * 8) continue;
    int side = (down == (area > 0)) ? 1 : 0;
    int k = ne[side]++;
    while (k > 0 && e[side][k - 1].ya > ay) e[side][k] = e[side][k - 1], k--;
    EdgeI *E = &e[side][k];
    edge_i(E, pp[ka].x, ay, pp[kb].x, by);
    if (at) {
      int32_t sa = (int32_t)(at[ka] & 255), sb = (int32_t)(at[kb] & 255);
      int32_t ua = (int32_t)(at[ka] >> 8 & 4095), ub = (int32_t)(at[kb] >> 8 & 4095);
      int32_t va = (int32_t)(at[ka] >> 20), vb = (int32_t)(at[kb] >> 20);
      E->s = sa, E->ds = sb - sa, E->u = ua, E->du = ub - ua, E->v = va, E->dv = vb - va;
    }
  }
  if (!ne[0] || !ne[1]) return;
  uint16_t col = q->color;
  int kind = q->kind;
  const Texture *tx = kind == K_TEX || kind == K_PERSP ? r_tex[q->color] : NULL;
  int alpha = q->alpha >> 3;
  int64_t za = fx_from_float(q->a, 16), zb16 = fx_from_float(q->b, 16), zc = fx_from_float(q->c, 16) + ((za + zb16) >> 1);
  int32_t da = za > (int64_t)30000 << 16 ? 30000 << 16 : za < -((int64_t)30000 << 16) ? -(30000 << 16) : (int32_t)za;
  int64_t ua = 0, ub = 0, uc = 0, va = 0, vb = 0, vc = 0;
  if (kind == K_PERSP) {
    const UV *w = &uvs[q->at];
    ua = fx_from_float(w->ua, 16), ub = fx_from_float(w->ub, 16), uc = fx_from_float(w->uc, 16) + ((ua + ub) >> 1);
    va = fx_from_float(w->va, 16), vb = fx_from_float(w->vb, 16), vc = fx_from_float(w->vc, 16) + ((va + vb) >> 1);
  }
  int li = 0, ri = 0;
  for (int y = ya; y < yb; y++) {
    int32_t Y = y * 8 + 4;
    while (li < ne[0] - 1 && Y >= e[0][li].yb) li++;
    while (ri < ne[1] - 1 && Y >= e[1][ri].yb) ri++;
    const EdgeI *L = &e[0][li], *R = &e[1][ri];
    if (Y < L->ya || Y >= L->yb || Y < R->ya || Y >= R->yb) continue;
    int32_t xl = edge_x(L, Y), xr = edge_x(R, Y);
    if (xl > xr) {
      int32_t t = xl;
      xl = xr, xr = t;
      const EdgeI *T = L;
      L = R, R = T;
    }
    int x0 = xl <= -(8 << 12) ? 0 : (xl + (4 << 12)) >> 15, x1 = xr >= SCREEN_W * 8 << 12 ? SCREEN_W : (xr + (4 << 12)) >> 15;
    if (x0 < 0) x0 = 0;
    if (x0 >= x1) continue;
    int64_t qz = zc + zb16 * y + za * x0;
    uint32_t z = qz < 0 ? 0 : qz > (int64_t)65535 << 16 ? (uint32_t)65535 << 16 : (uint32_t)qz;
    uint16_t *zb = zbuf + (y - r_y0) * SCREEN_W, *cb = r_col + (y - r_y0) * SCREEN_W;
    if (kind == K_FLAT) {
      if (alpha >= 31) {
        for (int x = x0; x < x1; x++, z += (uint32_t)da) {
          uint16_t zz = (uint16_t)(z >> 16);
          if (zz > zb[x]) zb[x] = zz, cb[x] = col;
        }
      } else {
        for (int x = x0; x < x1; x++, z += (uint32_t)da)
          if ((uint16_t)(z >> 16) > zb[x]) cb[x] = r_mix565(cb[x], col, alpha);
      }
      continue;
    }
    if (kind == K_PERSP) {
      int light = q->alpha;
      uint32_t (*run)(uint16_t *, const uint16_t *, uint16_t *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                      const Texture *, int) = tex_run_of(tx);
      int64_t qu = uc + ub * y + ua * x0, qv = vc + vb * y + va * x0;
      int32_t u = 0, v = 0;
      bool known = false;
      for (int x = x0; x < x1;) {
        int n = x1 - x < 16 ? x1 - x : 16;
        uint16_t *zp = zb + x, *cp = cb + x, *ze = zp + n;
        int64_t qz2, qu2, qv2;
        if (n == 16) qz2 = qz + (za << 4), qu2 = qu + (ua << 4), qv2 = qv + (va << 4);
        else qz2 = qz + za * n, qu2 = qu + ua * n, qv2 = qv + va * n;
        uint32_t zt = z;
        uint16_t *zq = zp;
        do {
          if ((uint16_t)(zt >> 16) > *zq) break;
          zt += (uint32_t)da;
        } while (++zq < ze);
        if (zq == ze) {
          z = zt, x += n;
          qz = qz2, qu = qu2, qv = qv2;
          known = false;
          continue;
        }
        if (!known) persp(qz, qu, qv, &u, &v);
        int32_t u2, v2;
        persp(qz2, qu2, qv2, &u2, &v2);
        uint32_t du, dv;
        if (n == 16) du = (uint32_t)((u2 - u) >> 4), dv = (uint32_t)((v2 - v) >> 4);
        else {
          /* (over n without a division: 2^32 / n, rounded up) */
          static const int64_t over[16] = {0, 4294967296, 2147483648, 1431655766, 1073741824, 858993460, 715827883,
                                          613566757, 536870912, 477218589, 429496730, 390451573, 357913942, 330382100,
                                          306783379, 286331154};
          du = (uint32_t)(int32_t)((u2 - u) * over[n] >> 32), dv = (uint32_t)(int32_t)((v2 - v) * over[n] >> 32);
        }
        uint32_t k = (uint32_t)(zq - zp);
        z = run(zq, ze, cp + k, zt, (uint32_t)da, (uint32_t)u + du * k, du, (uint32_t)v + dv * k, dv, tx, light);
        x += n;
        qz = qz2, qu = qu2, qv = qv2, u = u2, v = v2;
        known = true;
      }
      continue;
    }
    /* shaded, and maybe textured: the light and the texture place from the edges, across (1 / width a reciprocal) */
    int32_t sl = edge_v(L, L->s, L->ds, Y), sr = edge_v(R, R->s, R->ds, Y), w = xr - xl;
    int32_t off = (x0 << 15) + (1 << 14) - xl, rw = 0, shw = 0;
    if (w > 328) {   /* (0.01 pixels) */
      shw = __builtin_clz((uint32_t)w);
      rw = fx_rcp((uint32_t)w << shw);
    }
#define ACROSS(a, b) (rw ? (int32_t)((int64_t)((b) - (a)) * rw >> (46 - shw)) : 0)
    int32_t ds = ACROSS(sl, sr), s = sl + (int32_t)((int64_t)ds * off >> 15);
    if (kind == K_SHADE) {
      for (int x = x0; x < x1; x++, z += (uint32_t)da, s += ds) {
        uint16_t zz = (uint16_t)(z >> 16);
        if (zz <= zb[x]) continue;
        int k = s >> 19;
        zb[x] = zz, cb[x] = k >= 32 ? col : r_mix565(0, col, k < 0 ? 0 : k);
      }
    } else {
      int32_t ul = edge_v(L, L->u, L->du, Y), ur = edge_v(R, R->u, R->du, Y);
      int32_t vl = edge_v(L, L->v, L->dv, Y), vr = edge_v(R, R->v, R->dv, Y);
      int32_t dux = ACROSS(ul, ur), dvx = ACROSS(vl, vr);
      /* (texture places are in 1/4 texels) */
      int32_t u = (ul + (int32_t)((int64_t)dux * off >> 15)) >> 2, du = dux >> 2;
      int32_t v = (vl + (int32_t)((int64_t)dvx * off >> 15)) >> 2, dv = dvx >> 2;
      uint32_t wm = (1u << tx->wl) - 1, hm = (1u << tx->hl) - 1, ts = 16u + tx->sh;
      int wl = tx->wl, clear = tx->clear;
      for (int x = x0; x < x1; x++, z += (uint32_t)da, s += ds, u += du, v += dv) {
        uint16_t zz = (uint16_t)(z >> 16);
        if (zz <= zb[x]) continue;
        uint32_t i = (((uint32_t)v >> ts) & hm) << wl | (((uint32_t)u >> ts) & wm), t = TEX_AT(tx->px, i);
        if (clear && !t) continue;
        int k = s >> 19;
        uint16_t c = tx->pal[t];
        zb[x] = zz, cb[x] = k >= 32 ? c : r_mix565(0, c, k < 0 ? 0 : k);
      }
    }
#undef ACROSS
  }
}
#endif

uint16_t r_floor_depth(float z) {
  float d = ZK / z;
  d -= d * (1.0f / 256);   /* (a hair farther: a shadow lying on it is drawn, what is under it is not) */
  return d >= 65535 ? 65535 : d <= 0 ? 0 : (uint16_t)d;
}

void r_band_depth(int y, int x0, int x1, uint16_t d) {
  uint16_t *zb = zbuf + (y - r_y0) * SCREEN_W;   /* (on a word: the buffer and its rows are) */
  int x = x0;
  if (x < x1 && x & 1) zb[x++] = d;
  /* (two a word) */
  uint32_t dd = d | (uint32_t)d << 16;
  for (; x + 7 < x1; x += 8) {
    uint32_t *w = (uint32_t *)(void *)(zb + x);
    w[0] = w[1] = w[2] = w[3] = dd;
  }
  for (; x + 1 < x1; x += 2) *(uint32_t *)(void *)(zb + x) = dd;
  if (x < x1) zb[x] = d;
}

void r_render(r_band_fn bg, r_band_fn overlay) {
  hz = r_565(r_haze_rgb);
  /* the see-through polygons after the others, in the order they came */
  if (nalpha) {
    int k = 0;
    for (int i = 0; i < npolys; i++)
      if (polys[i].alpha == 255 || polys[i].kind == K_PERSP) order[k++] = (uint16_t)i;
    for (int i = 0; i < npolys; i++)
      if (polys[i].alpha != 255 && polys[i].kind != K_PERSP) order[k++] = (uint16_t)i;
  }
  /* the opaque ones nearest first: what lies behind them is then passed over, not drawn and drawn over (a counting
   * sort by their nearest depths, its lists in the depth buffer's room, unused till the bands) */
  int opaque = npolys - nalpha;
  uint16_t *sorted = (uint16_t *)(void *)zbuf, *count = sorted + MAXP;
  for (int k = 0; k < 256; k++) count[k] = 0;
  for (int i = 0; i < opaque; i++) count[polys[order[i]].near]++;
  for (int k = 255, at = 0; k >= 0; k--) {
    int c = count[k];
    count[k] = (uint16_t)at, at += c;
  }
  for (int i = 0; i < opaque; i++) sorted[count[polys[order[i]].near]++] = order[i];
  for (int i = 0; i < opaque; i++) order[i] = sorted[i];
  for (int band = 0; band < NBANDS; band++) {
    r_y0 = band * BAND_H, r_y1 = r_y0 + BAND_H;
    /* (cleared a word at a time: the C library's is a byte at a time) */
    for (uint32_t *p = (uint32_t *)(void *)zbuf, *e = p + sizeof zbuf / 4; p < e; p += 4) p[0] = p[1] = p[2] = p[3] = 0;
    if (bg) bg();
    else
      for (int i = 0; i < SCREEN_W * BAND_H; i++) r_col[i] = 0;
    for (int i = 0; i < npolys; i++) {
      const Poly *q = &polys[order[i]];
#if NP_SOFT_FLOAT
      if (q->y1 > r_y0 && q->y0 < r_y1) raster_fx(q);
#else
      if (q->y1 > r_y0 && q->y0 < r_y1) raster(q);
#endif
    }
    if (overlay) overlay();
    plat_push(0, r_y0, SCREEN_W, BAND_H, r_col);
  }
}

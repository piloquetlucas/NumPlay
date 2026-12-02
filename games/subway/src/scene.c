/* The scenery and what stands on the tracks (scene.h).
 *
 * The ground is not polygons: it is flat, so each row of the screen below the horizon is one distance ahead, and
 * across the row the ground goes by evenly. Its colours across the yard are the game's own track seen from above
 * (data.c: the ballast, the sleepers, the rails), kept in tables, sharp ones near and blurred ones far (each half as
 * wide as the one before), and a row only reads its table at a steady step: no flicker on the far rails. The
 * sleepers come one row in so many: rows that see part of one get a table with them mixed in. Like the game's track,
 * the ground hides what is below it: the city's walls and floors go on down under the tracks (the game never shows
 * that part), so each row leaves its depth where the tracks are, and the polygons are drawn only above it.
 *
 * The city, the trains and the barriers are the game's models baked into a few flat faces with their detail
 * painted on (tools/bake.py): a stretch of city (SEG) at a time, its left and right sides, or a section (the
 * elevated line, a station, a tunnel) across. */
#include "actors.h"
#include "data.h"
#include "scene.h"

#define GROUND_W 384               /* entries of the sharpest table: 12 m at 32 a metre */
#define GROUND_X0 (-6.0f)
#define LEVELS 7
#define SLEEPER (15 * U)           /* from one sleeper to the next */
#define SLEEPER_Z0 (5.6f * U)      /* where one starts in that */
#define SLEEPER_W (4.4f * U)
#define TRACKS (30 * U)            /* the three tracks reach this far to each side (the table's ballast) */
#define COLD __attribute__((optimize("Os")))   /* (once: small rather than fast) */

enum { G_NONE, G_SLEEPER, G_MIX, G_KINDS };
static uint16_t ground[G_KINDS][GROUND_W * 2];   /* levels one after the other */
static const int level_at[LEVELS] = {0, 384, 576, 672, 720, 744, 756};
static uint16_t sky[SCREEN_H];
static int horizon;                /* the first row of ground */

/* each row of ground: its table (its level), where it starts and its step (16.16), its haze; the tracks' pixels
 * and depth */
typedef struct {
  const uint16_t *lut;
  int32_t u, du;
  int16_t x0, x1;
  uint16_t depth;
  uint8_t level, haze;
} GroundRow;
static GroundRow rows[SCREEN_H];

/* ---------------------------------------------------------------- the ground's colours */
static uint32_t rgb888(uint16_t c) {
  return (uint32_t)(c >> 11) * 255 / 31 << 16 | (uint32_t)((c >> 5) & 63) * 255 / 63 << 8 | (uint32_t)(c & 31) * 255 / 31;
}
COLD static void ground_tables(void) {
  uint32_t acc[GROUND_W];
  for (int kind = 0; kind < G_KINDS; kind++) {
    for (int i = 0; i < GROUND_W; i++) {
      uint32_t a = rgb888(ground_pal[ground_px[i]]), b = rgb888(ground_pal[ground_px[GROUND_W + i]]);
      acc[i] = kind == G_NONE ? a : kind == G_SLEEPER ? b : r_mix888(a, b, 75);
    }
    for (int l = 0; l < LEVELS; l++) {
      int n = GROUND_W >> l;
      for (int i = 0; i < n; i++) ground[kind][level_at[l] + i] = r_565(acc[i]);
      /* the next level: each two averaged */
      for (int i = 0; i < n / 2; i++) {
        uint32_t a = acc[2 * i], b = acc[2 * i + 1];
        acc[i] = ((((a >> 16) & 255) + ((b >> 16) & 255)) / 2) << 16 | ((((a >> 8) & 255) + ((b >> 8) & 255)) / 2) << 8 |
                 (((a & 255) + (b & 255)) / 2);
      }
    }
  }
}

static void faces_make(void);
COLD void scene_init(void) {
  ground_tables();
  faces_make();
  /* (the same on every calculator: the slower ones (N0110, N0115) draw it all as fast, see r3d.c) */
  r_haze0 = 80, r_haze1 = 200;
  r_haze_rgb = 0xCFEFFF;
  r_far = 34;
}

/* (Subway City's tunnel is a hall with a glass roof: as light inside as out) */
float scene_light(float z) { (void)z; return 1.0f; }
uint32_t scene_lit(uint32_t rgb, float z) { (void)z; return rgb; }

/* ---------------------------------------------------------------- the camera, the sky, the ground's rows */
/* the part of [a, b] on sleepers */
static float on_sleepers(float a, float b) {
  float n = 0, s = (float)(int)(a / SLEEPER) * SLEEPER + SLEEPER_Z0 - SLEEPER;
  for (; s < b; s += SLEEPER) {
    float lo = s > a ? s : a, hi = s + SLEEPER_W < b ? s + SLEEPER_W : b;
    if (hi > lo) n += hi - lo;
  }
  return n / (b - a);
}

void scene_camera(float x, float y, float z, float pitch, float f, float cy) {
  r_camera(x, y, z, pitch, f, 160, cy);
  /* the horizon: the row looking level */
  float kh = cam.sp / cam.cp;
  horizon = (int)(cam.cy - kh * cam.f) + 1;
  if (horizon < 0) horizon = 0;
  /* the game's sky: deep blue up high, pale at the horizon */
  for (int y = 0; y < SCREEN_H; y++) {
    int t = horizon > 0 ? y * 256 / (horizon + 4) : 256;
    t = t * t / 256;
    sky[y] = r_565(r_mix888(0x3E9BE0, 0xCDEEFC, t > 256 ? 256 : t));
  }
  for (int y = horizon; y < SCREEN_H; y++) {
    GroundRow *g = &rows[y];
    float k = (cam.cy - ((float)y + 0.5f)) / cam.f, den = k * cam.cp - cam.sp;
    if (den > -1e-4f) {
      g->lut = NULL;
      continue;
    }
    float zc = -cam.y / den;                     /* the distance ahead, from the camera */
    float wz = cam.z + zc * (k * cam.sp + cam.cp);
    float k2 = (cam.cy - ((float)y + 1.5f)) / cam.f, den2 = k2 * cam.cp - cam.sp;
    float wz2 = den2 < -1e-4f ? cam.z + -cam.y / den2 * (k2 * cam.sp + cam.cp) : wz + 100;
    float dz = wz2 - wz;
    if (zc > 400) {
      g->lut = NULL;
      continue;
    }
    int kind;
    if (dz < 0.1f) {
      float s = wz - (float)(int)(wz / SLEEPER) * SLEEPER;
      if (s < 0) s += SLEEPER;
      kind = s >= SLEEPER_Z0 && s < SLEEPER_Z0 + SLEEPER_W ? G_SLEEPER : G_NONE;
    } else if (dz >= SLEEPER) kind = G_MIX;
    else {
      float c = on_sleepers(wz, wz + dz);
      kind = c < 0.25f ? G_NONE : c > 0.75f ? G_SLEEPER : G_MIX;
    }
    float step = zc / cam.f * 32;   /* entries of the sharpest table a pixel */
    int l = 0;
    while (step > 1.4f && l < LEVELS - 1) step *= 0.5f, l++;
    float scale = (float)(32 >> l);
    g->lut = ground[kind] + level_at[l];
    g->level = (uint8_t)l;
    g->u = (int32_t)(((cam.x + (0.5f - cam.cx) * zc / cam.f) - GROUND_X0) * scale * 65536);
    g->du = (int32_t)(zc / cam.f * scale * 65536);
    float h = (zc - r_haze0) / (r_haze1 - r_haze0);
    g->haze = (uint8_t)(h <= 0 ? 0 : h >= 1 ? 255 : (int)(h * 255));
    /* the pixels whose middles see the tracks */
    float px = cam.f / zc, xa = cam.cx - 0.5f + (-TRACKS - cam.x) * px, xb = cam.cx - 0.5f + (TRACKS - cam.x) * px;
    g->x0 = (int16_t)(xa <= 0 ? 0 : xa >= SCREEN_W ? SCREEN_W : (int)xa + ((float)(int)xa < xa));
    g->x1 = (int16_t)(xb < 0 ? 0 : xb >= SCREEN_W - 1 ? SCREEN_W : (int)xb + 1);
    g->depth = r_floor_depth(zc);
  }
}

/* clouds: a few, far away, made of discs */
static void clouds(uint16_t *row, int y) {
  static const int8_t puff[5][3] = {{0, 0, 14}, {-16, 5, 10}, {16, 4, 11}, {-28, 9, 7}, {28, 9, 7}};
  for (int c = 0; c < 4; c++) {
    float cx = (float)((c * 97 + 30) % 340) - 10 - cam.x * 2, cy = (float)(horizon - 58 + (c * 37) % 30);
    for (int p = 0; p < 5; p++) {
      float px = cx + puff[p][0], py = cy + puff[p][1], r = puff[p][2];
      float dy = (float)y + 0.5f - py;
      if (dy * dy >= r * r) continue;
      float w = __builtin_sqrtf(r * r - dy * dy);
      int x0 = (int)(px - w), x1 = (int)(px + w);
      if (x0 < 0) x0 = 0;
      if (x1 > SCREEN_W) x1 = SCREEN_W;
      for (int x = x0; x < x1; x++) row[x] = r_mix565(row[x], 0xFFFF, 24);
    }
  }
}

/* two pixels as one word, a left of b, in the CPU's byte order */
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define PX_PAIR(a, b) ((a) << 16 | (b))
#else
#define PX_PAIR(a, b) ((a) | (b) << 16)
#endif
void scene_background(void) {
  /* (rows with the same table and haze share the hazed copy) */
  static uint16_t hazed[GROUND_W];
  static const uint16_t *hazed_lut;
  static int hazed_t = -1;
  uint16_t haze = r_565(r_haze_rgb);
  for (int y = r_y0; y < r_y1; y++) {
    uint16_t *p = r_col + (y - r_y0) * SCREEN_W;
    if (y < horizon || !rows[y].lut) {
      uint16_t c = y < horizon ? sky[y] : haze;
      for (int x = 0; x < SCREEN_W; x++) p[x] = c;
      if (y < horizon) clouds(p, y);
      continue;
    }
    const GroundRow *g = &rows[y];
    const uint16_t *lut = g->lut;
    uint32_t n = GROUND_W >> g->level;
    if (g->haze) {
      int t = (g->haze + 4) >> 3;
      if (lut != hazed_lut || t != hazed_t) {
        for (uint32_t i = 0; i < n; i++) hazed[i] = r_mix565(lut[i], haze, t);
        hazed_lut = lut, hazed_t = t;
      }
      lut = hazed;
    }
    uint16_t left = lut[0], right = lut[n - 1];
    int32_t u = g->u, du = g->du;
    /* the pixels left of the table's first entry, those on it, those right of its last */
    int x = 0, xa = 0, xb = SCREEN_W;
    if (u < 0) xa = (int)((-(int64_t)u + du - 1) / du);
    int64_t end = ((int64_t)n << 16) - u;
    if (end <= 0) xb = 0;
    else if ((int64_t)du * SCREEN_W > end) xb = (int)((end + du - 1) / du);
    if (xa > SCREEN_W) xa = SCREEN_W;
    if (xb < xa) xb = xa;
    for (; x < xa; x++) p[x] = left;
    u += du * xa;
    /* (two pixels a word, from a pixel on a word) */
    if (x < xb && (uintptr_t)(p + x) & 2) p[x++] = lut[(uint32_t)u >> 16], u += du;
    for (; x + 3 < xb; x += 4, u += 4 * du) {
      uint32_t *w = (uint32_t *)(void *)(p + x);
      w[0] = PX_PAIR(lut[(uint32_t)u >> 16], (uint32_t)lut[(uint32_t)(u + du) >> 16]);
      w[1] = PX_PAIR(lut[(uint32_t)(u + 2 * du) >> 16], (uint32_t)lut[(uint32_t)(u + 3 * du) >> 16]);
    }
    for (; x + 1 < xb; x += 2, u += 2 * du)
      *(uint32_t *)(void *)(p + x) = PX_PAIR(lut[(uint32_t)u >> 16], (uint32_t)lut[(uint32_t)(u + du) >> 16]);
    if (x < xb) p[x++] = lut[(uint32_t)u >> 16];
    for (; x < SCREEN_W; x++) p[x] = right;
    if (g->x0 < g->x1) r_band_depth(y, g->x0, g->x1, g->depth);
  }
}

/* ---------------------------------------------------------------- the game's baked models */
static int lit = 256;      /* the light on the baked faces (full) */

/* the part of polygon (v, uv, n) where s (coordinate axis of a corner, 0 x 1 y) - at has the sign of s; corners out */
static int keep_side(const V3 *v, const float *uv, int n, V3 *ov, float *ouv, int axis, float at, float sign) {
  int m = 0;
  for (int i = 0, j = n - 1; i < n; j = i++) {
    float di = sign * ((axis ? v[i].y : v[i].x) - at), dj = sign * ((axis ? v[j].y : v[j].x) - at);
    if ((di >= 0) != (dj >= 0)) {
      float t = dj / (dj - di);
      ov[m] = (V3){v[j].x + t * (v[i].x - v[j].x), v[j].y + t * (v[i].y - v[j].y), v[j].z + t * (v[i].z - v[j].z)};
      ouv[2 * m] = uv[2 * j] + t * (uv[2 * i] - uv[2 * j]), ouv[2 * m + 1] = uv[2 * j + 1] + t * (uv[2 * i + 1] - uv[2 * j + 1]);
      m++;
    }
    if (di >= 0) ov[m] = v[i], ouv[2 * m] = uv[2 * i], ouv[2 * m + 1] = uv[2 * i + 1], m++;
  }
  return m;
}

/* a baked face. A wall across the tracks (where the elevated line, a station or the tunnel starts or ends) has the
 * tracks' own section painted at its foot, a little above the ground where its picture's texels straddle it, a dark
 * line across them: over the tracks, nothing of it is drawn below CLEAR (nothing of a wall stands there) */
#define CLEAR 0.3f
static bool walls;         /* the faces drawn are the city's (stretch) */
static void face(const V3 *v, const float *uv, int n, int tex, uint16_t avg) {
  float xa = v[0].x, xb = v[0].x, ya = v[0].y, yb = v[0].y, za = v[0].z, zb = v[0].z;
  for (int k = 1; k < n; k++) {
    xa = __builtin_fminf(xa, v[k].x), xb = __builtin_fmaxf(xb, v[k].x), ya = __builtin_fminf(ya, v[k].y);
    yb = __builtin_fmaxf(yb, v[k].y), za = __builtin_fminf(za, v[k].z), zb = __builtin_fmaxf(zb, v[k].z);
  }
  /* (the city's floors, below the camera: after what stands on them) */
  int fl = walls && yb - ya < 0.02f && yb < cam.y ? P_LATE : 0;
  /* (any other face of the city: nothing of it is drawn well below the ground over the tracks, where the ground hides it;
   * just below it, the ground's pixels at the tracks' edges still let it show as it is) */
  float clear = zb - za > 0.02f ? -0.5f : CLEAR;
  if (!walls || ya >= clear || xb <= -TRACKS || xa >= TRACKS) {
    r_poly_tex_avg(v, uv, n, tex, lit, fl, avg);
    return;
  }
  V3 a[12], b[12];
  float ua[24], ub[24];
  /* left of the tracks, right of them, and over them above CLEAR */
  int k = keep_side(v, uv, n, a, ua, 0, -TRACKS, -1);
  if (k >= 3) r_poly_tex_avg(a, ua, k, tex, lit, fl, avg);
  k = keep_side(v, uv, n, a, ua, 0, TRACKS, 1);
  if (k >= 3) r_poly_tex_avg(a, ua, k, tex, lit, fl, avg);
  k = keep_side(v, uv, n, a, ua, 0, -TRACKS, 1);
  if (k >= 3) k = keep_side(a, ua, k, b, ub, 0, TRACKS, -1);
  if (k >= 3) k = keep_side(b, ub, k, a, ua, 1, clear, 1);
  if (k >= 3) r_poly_tex_avg(a, ua, k, tex, lit, fl, avg);
}

/* is a face of a baked model placed at z oz big enough on the screen to be seen? Its area over its distance squared,
 * SEEN pixels or more where nothing is in the haze, more in the haze, none past r_haze1 (there it is the haze's
 * colour). So it comes in small and pale, whatever its place in the model's list. Each face's nearest z and its area are worked out once (face_z, face_a) */
#define SEEN 40.0f
#define FACES 1400
static int8_t face_z[FACES];    /* its nearest z in the model, quarter metres */
static uint8_t face_a[FACES];   /* log2 of its area in cm^2, eighths */
static const BModel *const *model_list(int *n);
/* log2 of a positive number, in eighths (a float's exponent and mantissa: near enough) */
static int log8(float x) {
  union {
    float f;
    uint32_t u;
  } b = {x};
  return (int)(b.u >> 20) - (127 << 3);
}
/* a baked face's corners: c, or a parallelogram's three and its last made in four */
static inline const BCorner *corners(const BCorner *c, int fn, BCorner *four) {
  if (!(fn & BF_PARA)) return c;
  four[0] = c[0], four[1] = c[1], four[2] = c[2];
  four[3] = (BCorner){(int16_t)(c[0].x + c[2].x - c[1].x), (int16_t)(c[0].y + c[2].y - c[1].y), (int16_t)(c[0].z + c[2].z - c[1].z),
                      (uint8_t)(c[0].u + c[2].u - c[1].u), (uint8_t)(c[0].v + c[2].v - c[1].v)};
  return four;
}
COLD static void faces_make(void) {
  int nm, k = 0;
  const BModel *const *ms = model_list(&nm);
  for (int i = 0; i < nm; i++)
    for (int j = 0, first = 0; j < ms[i]->n && k < FACES; first += BF_KEPT(ms[i]->fn[j]), j++, k++) {
      BCorner four[4];
      const BCorner *c = corners(ms[i]->c + first, ms[i]->fn[j], four);
      int n = BF_N(ms[i]->fn[j]), zn = c[0].z;
      float ax = 0, ay = 0, az = 0;
      for (int q = 1; q < n; q++) zn = c[q].z < zn ? c[q].z : zn;
      for (int q = 1; q + 1 < n; q++) {
        float ux = c[q].x - c[0].x, uy = c[q].y - c[0].y, uz = c[q].z - c[0].z, vx = c[q + 1].x - c[0].x, vy = c[q + 1].y - c[0].y,
              vz = c[q + 1].z - c[0].z;
        ax += uy * vz - uz * vy, ay += uz * vx - ux * vz, az += ux * vy - uy * vx;
      }
      int z = zn >= 0 ? zn / 25 : -((-zn + 24) / 25), a = log8(0.5f * __builtin_sqrtf(ax * ax + ay * ay + az * az) + 1);
      face_z[k] = (int8_t)(z < -128 ? -128 : z > 127 ? 127 : z), face_a[k] = (uint8_t)(a < 0 ? 0 : a > 255 ? 255 : a);
    }
}
static bool seen(int k, float oz) {
  if (k >= FACES) return true;
  float d = oz + face_z[k] * 0.25f - cam.z;
  if (d >= r_haze1) return false;
  if (d < 2) return true;
  float h = d > r_haze0 ? (d - r_haze0) / (r_haze1 - r_haze0) : 0;
  return face_a[k] >= log8(SEEN * 1e4f * d * d / (cam.f * cam.f * (1 - h)));
}

/* a baked model placed at (ox, oy, oz), its faces big enough on the screen; mirrored (x to -x: the city's right side
 * is its left side's mirror) */
static void bmodel_m(const BModel *m, float ox, float oy, float oz, bool mirror) {
  float z0 = oz + m->box[2] * 0.01f, z1 = oz + m->box[5] * 0.01f;
  if (z1 < cam.z || z0 > cam.z + r_haze1) return;
  /* (all of it to one side out of view: nothing to draw) */
  float sx = mirror ? -0.01f : 0.01f;
  float x0 = ox + (mirror ? m->box[3] : m->box[0]) * sx, x1 = ox + (mirror ? m->box[0] : m->box[3]) * sx;
  float zn = z0 > cam.z + 0.5f ? z0 : cam.z + 0.5f;
  float reach = (z1 - cam.z) * (cam.cx + 4) / cam.f;
  if (x0 > cam.x + reach || x1 < cam.x - reach) return;
  (void)zn;
  /* (its faces' first place in face_z and face_a) */
  int nm, at = 0;
  const BModel *const *ms = model_list(&nm);
  for (int i = 0; i < nm && ms[i] != m; i++) at += ms[i]->n;
  /* (texture places: 0..255 across the full picture, which counts 2^(wl + sh) texels) */
  const Texture *tx = r_tex[m->tex];
  float su = (float)(1 << (tx->wl + tx->sh)) * (1 / 255.0f), sv = (float)(1 << (tx->hl + tx->sh)) * (1 / 255.0f);
  const BCorner *c = m->c;
  for (int i = 0; i < m->n; c += BF_KEPT(m->fn[i]), i++) {
    int fn = m->fn[i], n = BF_N(fn);
    if (n < 3 || !seen(at + i, oz)) continue;
    /* (the medium street's wall under its edge, below the ground: never seen from the tracks, however high) */
    if (m == &bm_med_01_l && i == 1) continue;
    V3 v[8];
    float uv[16];
    BCorner four[4];
    const BCorner *cs = corners(c, fn, four);
    for (int k = 0; k < n; k++) {
      const BCorner *e = cs + (mirror ? n - 1 - k : k);   /* (mirrored: the corners the other way round, still clockwise) */
      v[k] = (V3){ox + e->x * sx, oy + e->y * 0.01f, oz + e->z * 0.01f};
      uv[2 * k] = e->u * su, uv[2 * k + 1] = e->v * sv;
    }
    /* (turned away from the camera: not drawn, nothing more worked out) */
    {
      float ax = v[1].x - v[0].x, ay = v[1].y - v[0].y, az = v[1].z - v[0].z;
      float bx = v[2].x - v[0].x, by = v[2].y - v[0].y, bz = v[2].z - v[0].z;
      float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
      float dx = cam.x - v[0].x, dy = cam.y - v[0].y, dz = cam.z - v[0].z, s = nx * dx + ny * dy + nz * dz;
      /* (clearly: by more than 3 degrees, whatever the face's corners) */
      bool back = s < 0 && s * s > 0.0025f * (nx * nx + ny * ny + nz * nz) * (dx * dx + dy * dy + dz * dz);
      if (back) continue;
    }
    face(v, uv, n, m->tex, m->avg[i]);
  }
}
static void bmodel(const BModel *m, float ox, float oy, float oz) { bmodel_m(m, ox, oy, oz, false); }

/* ---------------------------------------------------------------- the city */
/* the kinds of street (their left sides; the right side is one of them mirrored) */
#define STREETS 3
static const BModel *const street[STREETS] = {&bm_low_01_l, &bm_med_01_l, &bm_high_01_l};
static const BModel *const sections[3][3] = {
  {&bm_pillars_start, &bm_pillars_mid, &bm_pillars_end},
  {&bm_pillars_start, &bm_pillars_mid, &bm_pillars_end},   /* (a station: not kept, the elevated line instead) */
  {&bm_tube_start, &bm_tube_mid, &bm_tube_end},
};
/* every baked model, the city's first (the busiest) */
static const BModel *const models[] = {
  &bm_low_01_l, &bm_med_01_l, &bm_high_01_l, &bm_pillars_start, &bm_pillars_mid, &bm_pillars_end, &bm_tube_start, &bm_tube_mid,
  &bm_tube_end, &bm_car_sub, &bm_car_sub_wagon, &bm_car_standard, &bm_car_standard_wagon, &bm_car_cargo1, &bm_car_cargo2, &bm_car_freight, &bm_car_ramp, &bm_barrier_jump,
  &bm_barrier_roll, &bm_barrier_standard,
};
static const BModel *const *model_list(int *n) {
  *n = (int)(sizeof models / sizeof models[0]);
  return models;
}

static void stretch(int seg) {
  float z0 = (float)seg * SEG;
  Stretch s = world_stretch(seg);
  walls = true;
  if (s.kind == SC_STREET) {
    bmodel(street[s.part % STREETS], 0, 0, z0);
    bmodel_m(street[(s.right + 1) % STREETS], 0, 0, z0, true);
  } else bmodel(sections[s.kind - 1][s.part], 0, 0, z0);
  walls = false;
  lit = 256;
}

/* ---------------------------------------------------------------- trains, barriers, coins */
static const BModel *car_model(int look, int c, bool head, bool moving) {
  if (look == TR_CARGO) {
    if (head && moving) return &bm_car_freight;
    return c & 1 ? &bm_car_cargo2 : &bm_car_cargo1;
  }
  if (look == TR_STANDARD) return head ? &bm_car_standard : &bm_car_standard_wagon;
  return head ? &bm_car_sub : &bm_car_sub_wagon;
}

static void train(const Obstacle *o, float zfar) {
  float lx = LANE_X(o->lane), z = o->z0;
  bool moving = o->type == O_MOVING;
  for (int c = 0; c < o->cars; c++, z += CAR_LEN) {
    if (z > zfar) break;
    if (z + CAR_LEN < cam.z) continue;
    bool head = c == 0 && o->v != 1;
    bmodel(car_model(o->look, c, head, moving), lx, 0, z);
    if (head && moving) {
      /* the headlights' glow */
      float x0 = lx - TRAIN_W, x1 = lx + TRAIN_W;
      V3 g[4] = {{x0 - 0.5f, 2.2f, z - 0.2f}, {x1 + 0.5f, 2.2f, z - 0.2f}, {x1 + 0.5f, 0.2f, z - 0.2f}, {x0 - 0.5f, 0.2f, z - 0.2f}};
      r_poly(g, 4, 0xFFF6C0, P_ALPHA, 70);
    }
  }
}

static void barrier(const Obstacle *o) {
  float lx = LANE_X(o->lane);
  const BModel *m = o->type == O_HURDLE ? &bm_barrier_jump : o->type == O_HIGHBAR ? &bm_barrier_roll : &bm_barrier_standard;
  bmodel(m, lx, 0, o->z0);
}

void scene_draw(float t) {
  /* (near things first: what they hide is then left out pixel by pixel, without being drawn) */
  float zfar = cam.z + r_haze1;
  for (int i = 0; i < nobs; i++) {
    const Obstacle *o = &obs[i];
    if (o->z0 > zfar || o->z1 < cam.z) continue;
    if (o->type == O_TRAIN || o->type == O_MOVING) train(o, zfar);
    else if (o->type == O_RAMP) bmodel(&bm_car_ramp, LANE_X(o->lane), 0, o->z0 + 6.3f * U);
    else barrier(o);
  }
  for (int i = 0; i < nitems; i++) {
    const Item *it = &items[i];
    if (it->z > cam.z + r_haze1 || it->z < cam.z + 1) continue;   /* (past r_haze1 it is the haze's colour) */
    if (it->kind == I_COIN) actors_coin(it, t, scene_light(it->z));
    else actors_pickup(it, t);
  }
  int b0 = (int)(cam.z / SEG) - (cam.z < 0), b1 = (int)(zfar / SEG);
  for (int b = b0; b <= b1; b++) stretch(b);
  lit = 256;
}

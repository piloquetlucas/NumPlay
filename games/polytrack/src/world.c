/* The track (world.h): the official track's parts from data.c, placed and turned on the 5 m grid. Every position is
 * a whole number of 1/256 m plus a multiple of 5 m, so the physics triangles come out exact. */
#include <string.h>
#include "world.h"

world_t W;

static void inst_setup(void);
static int floordiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
static int ffloor(float f) {
  int i = (int)f;
  return (float)i > f ? i - 1 : i;
}

PT_COLD void world_load(int track) {
  memset(&W, 0, sizeof W);
  W.id = track;
  W.t = &pt_tracks[track];
  inst_setup();
  const pt_track *t = W.t;
  /* the mountains (createMountainVertices): radius from the track's extent in tiles */
  float dx = (float)(t->bx1 - t->bx0) * PT_PART_SIZE / 2.0f * 1.41421356f;
  float dz = (float)(t->bz1 - t->bz0) * PT_PART_SIZE / 2.0f * 1.41421356f;
  float r = pt_maxf(200.0f, 160.0f + pt_maxf(dx, dz));
  W.mr = r;
  W.mx = ((float)t->bx0 + (float)(t->bx1 - t->bx0) / 2.0f) * PT_PART_SIZE;
  W.mz = ((float)t->bz0 + (float)(t->bz1 - t->bz0) / 2.0f) * PT_PART_SIZE;
  int seg = (int)(r / 10.0f);
  if (seg > 160) seg = 160;
  W.mseg = seg;
  int k = 0;
#define NEXT() (k = (k + 1) % PT_MOUNTAIN_N, pt_mountain[k])
  for (int e = 0; e < seg; e++)
    for (int n = 0; n < 8; n++) {
      float h;
      if (n == 0 || n == 7) h = 0.0f;
      else if (n == 1 && NEXT() < 0.5f) h = 0.0f;
      else h = NEXT();
      W.mh[e][n] = (uint8_t)(h * 255.0f + 0.5f);
    }
#undef NEXT
}

uint32_t pt_scratch[1536];
_Static_assert(((PT_MAX_NCOL + 2) & ~1) + 2 * PT_MAX_NV <= sizeof pt_scratch, "pt_scratch: room for gathering");

/* the track's parts placed: each its fields (pt_track.w) in one bit field, at most 32 bits (tools/shrink.py) */
static uint8_t inst_bits, inst_shift[7];
static uint32_t inst_mask[7];
static void inst_setup(void) {
  int b = 0;
  for (int k = 0; k < 7; k++) inst_shift[k] = (uint8_t)b, inst_mask[k] = (1u << W.t->w[k]) - 1u, b += W.t->w[k];
  inst_bits = (uint8_t)b;
}

/* instance i of the track, in cell c */
static void inst_at(int i, int c, pt_inst *o) {
  const pt_track *t = W.t;
  uint32_t bit = (uint32_t)i * inst_bits;
  const uint8_t *q = pt_blob + t->inst + (bit >> 3);
  uint64_t w = ((uint64_t)q[0] | (uint64_t)q[1] << 8 | (uint64_t)q[2] << 16 | (uint64_t)q[3] << 24 | (uint64_t)q[4] << 32) >> (bit & 7);
  uint32_t v0 = (uint32_t)w;
#define F(k) (v0 >> inst_shift[k] & inst_mask[k])
  const uint8_t *pal = pt_tpal + t->pal;
  o->x = (int16_t)((t->gx0 + c % t->gw) * 8 + t->dx0 + (int)F(0));
  o->z = (int16_t)((t->gz0 + c / t->gw) * 8 + t->dz0 + (int)F(1));
  o->y = (uint8_t)F(2);
  o->part = pal[F(3)], o->orient = pal[t->npp + F(4)], o->color = pal[t->npp + t->npo + F(5)];
  o->mask = (uint8_t)F(6), o->pad = 0;
#undef F
}

void world_inst(int i, pt_inst *out) {
  /* (its cell: the last one starting at or before it) */
  const uint16_t *cells = pt_tcells + W.t->cell;
  int lo = 0, hi = W.t->gw * W.t->gh - 1;
  while (lo < hi) {
    int m = (lo + hi + 1) / 2;
    if (cells[m] <= i) lo = m;
    else hi = m - 1;
  }
  inst_at(i, lo, out);
}
int world_track_of(int id) {
  for (int k = 0; k < PT_NTRACKS; k++)
    if (pt_tracks[k].id == id) return k;
  return 0;
}

const int8_t *world_orient(const pt_inst *in) { return &pt_orient[(in->orient >> 2) * 36 + (in->orient & 3) * 9]; }
v3 world_origin(const pt_inst *in) {
  return V3((float)in->x * PT_PART_SIZE, (float)in->y * PT_PART_SIZE, (float)in->z * PT_PART_SIZE);
}
static v3 orient_apply(const int8_t *o, v3 p) {
  return V3((float)o[0] * p.x + (float)o[1] * p.y + (float)o[2] * p.z, (float)o[3] * p.x + (float)o[4] * p.y + (float)o[5] * p.z,
            (float)o[6] * p.x + (float)o[7] * p.y + (float)o[8] * p.z);
}
static v3 orient_back(const int8_t *o, v3 p) {
  return V3((float)o[0] * p.x + (float)o[3] * p.y + (float)o[6] * p.z, (float)o[1] * p.x + (float)o[4] * p.y + (float)o[7] * p.z,
            (float)o[2] * p.x + (float)o[5] * p.y + (float)o[8] * p.z);
}
v3 world_apply(const pt_inst *in, v3 local) { return vadd(orient_apply(world_orient(in), local), world_origin(in)); }

static void box_apply(const int8_t *o, v3 o0, v3 lo, v3 hi, v3 *wlo, v3 *whi) {
  v3 c = vmul(vadd(lo, hi), 0.5f), h = vmul(vsub(hi, lo), 0.5f);
  v3 wc = vadd(orient_apply(o, c), o0);
  v3 wh = V3(pt_absf((float)o[0]) * h.x + pt_absf((float)o[1]) * h.y + pt_absf((float)o[2]) * h.z,
             pt_absf((float)o[3]) * h.x + pt_absf((float)o[4]) * h.y + pt_absf((float)o[5]) * h.z,
             pt_absf((float)o[6]) * h.x + pt_absf((float)o[7]) * h.y + pt_absf((float)o[8]) * h.z);
  *wlo = vsub(wc, wh), *whi = vadd(wc, wh);
}

void world_box(const pt_inst *in, v3 *lo, v3 *hi) {
  const pt_part *p = &pt_parts[in->part];
  v3 l = V3((float)p->lo[0] / PT_FIX, (float)p->lo[1] / PT_FIX, (float)p->lo[2] / PT_FIX);
  v3 h = V3((float)p->hi[0] / PT_FIX, (float)p->hi[1] / PT_FIX, (float)p->hi[2] / PT_FIX);
  box_apply(world_orient(in), world_origin(in), l, h, lo, hi);
}

void world_cell(int c, void (*f)(int i, const pt_inst *in, void *ctx), void *ctx) {
  const pt_track *t = W.t;
  for (int i = pt_tcells[t->cell + c]; i < pt_tcells[t->cell + c + 1]; i++) {
    pt_inst in;
    inst_at(i, c, &in);
    f(i, &in, ctx);
  }
}

void world_query(v3 lo, v3 hi, void (*f)(int i, const pt_inst *in, void *ctx), void *ctx) {
  const pt_track *t = W.t;
  float reach = (float)t->reach;
  int cx0 = ffloor((lo.x - reach) / 40.0f) - t->gx0, cx1 = ffloor((hi.x + reach) / 40.0f) - t->gx0;
  int cz0 = ffloor((lo.z - reach) / 40.0f) - t->gz0, cz1 = ffloor((hi.z + reach) / 40.0f) - t->gz0;
  if (cx0 < 0) cx0 = 0;
  if (cz0 < 0) cz0 = 0;
  if (cx1 >= t->gw) cx1 = t->gw - 1;
  if (cz1 >= t->gh) cz1 = t->gh - 1;
  for (int cz = cz0; cz <= cz1; cz++)
    for (int cx = cx0; cx <= cx1; cx++) {
      int c = cz * t->gw + cx;
      for (int i = pt_tcells[t->cell + c]; i < pt_tcells[t->cell + c + 1]; i++) {
        pt_inst in;
        inst_at(i, c, &in);
        v3 a, b;
        world_box(&in, &a, &b);
        if (a.x > hi.x || b.x < lo.x || a.y > hi.y || b.y < lo.y || a.z > hi.z || b.z < lo.z) continue;
        f(i, &in, ctx);
      }
    }
}

/* ------------------------------------------------------------------ gathering physics triangles */
typedef struct {
  v3 lo, hi;
  wtri *out;
  int n, max;
} gather_t;

static void add_tri(gather_t *g, v3 a, v3 b, v3 c) {
  float x0 = pt_minf(a.x, pt_minf(b.x, c.x)), x1 = pt_maxf(a.x, pt_maxf(b.x, c.x));
  float y0 = pt_minf(a.y, pt_minf(b.y, c.y)), y1 = pt_maxf(a.y, pt_maxf(b.y, c.y));
  float z0 = pt_minf(a.z, pt_minf(b.z, c.z)), z1 = pt_maxf(a.z, pt_maxf(b.z, c.z));
  if (x0 > g->hi.x || x1 < g->lo.x || y0 > g->hi.y || y1 < g->lo.y || z0 > g->hi.z || z1 < g->lo.z) return;
  v3 n = vcross(vsub(b, a), vsub(c, a));
  float l = vlen(n);
  if (!(l > 1e-9f)) return;
  if (g->n >= g->max) return;
  wtri *w = &g->out[g->n++];
  w->a = a, w->b = b, w->c = c;
  w->n = vmul(n, 1.0f / l);
  w->d = vdot(w->n, a);
}

/* a physics triangle's cells on its part's 5 m grid, as tools/pack.py put it in them: those its box (0.05 m wider)
   meets, from the part's corner lo (in 1/256 m: floor((256 v - 256 lo - 12.8) / 1280)) */
static int cell_lo(int32_t v, int lo, int n) {
  int32_t c = 5 * (v - lo) - 64;
  c = c >= 0 ? c / 6400 : -((-c + 6399) / 6400);
  return c < 0 ? 0 : c >= n ? n - 1 : c;
}
static int cell_hi(int32_t v, int lo, int n) {
  int32_t c = 5 * (v - lo) + 64;
  c = c >= 0 ? c / 6400 : -((-c + 6399) / 6400);
  return c < 0 ? 0 : c >= n ? n - 1 : c;
}

/* The part's triangles meeting the query's cells, in the order the game's grid gave them: cell by cell (z, then x),
   each triangle at the first of its cells, by number in a cell, while there is room. The grid isn't kept: each
   triangle's cells come from its corners (blocks of triangles whose cells are all elsewhere skipped); those kept are
   put in that order after, or when there's no room for all, a second pass puts each where that order has it. */
static void gather_inst(int i, const pt_inst *in, void *ctx) {
  (void)i;
  gather_t *g = ctx;
  const pt_part *p = &pt_parts[in->part];
  const int8_t *o = world_orient(in);
  v3 o0 = world_origin(in);
  /* the query box in the part's space */
  v3 a = orient_back(o, vsub(g->lo, o0)), b = orient_back(o, vsub(g->hi, o0));
  v3 l = V3(pt_minf(a.x, b.x), pt_minf(a.y, b.y), pt_minf(a.z, b.z));
  float px = (float)p->lo[0] / PT_FIX, pz = (float)p->lo[2] / PT_FIX;
  int gx0 = ffloor((l.x - px) / 5.0f), gx1 = ffloor((pt_maxf(a.x, b.x) - px) / 5.0f);
  int gz0 = ffloor((l.z - pz) / 5.0f), gz1 = ffloor((pt_maxf(a.z, b.z) - pz) / 5.0f);
  if (gx0 < 0) gx0 = 0;
  if (gz0 < 0) gz0 = 0;
  if (gx1 >= p->gx) gx1 = p->gx - 1;
  if (gz1 >= p->gz) gz1 = p->gz - 1;
  if (gx0 > gx1 || gz0 > gz1) return;
  uint32_t mask = p->simple ? pt_masks[W.t->mask + in->mask] : 0xFFFFFFFFu;
  int qw = gx1 - gx0 + 1, ncell = qw * (gz1 - gz0 + 1);   /* (< 255: tools/shrink.py) */
  uint8_t *first = (uint8_t *)pt_scratch;   /* each triangle's cell, 255: not kept */
  /* each vertex's cells in x and z (with the 0.05 m on each side, so the last is the first or the next): the
     first x (5 bits), 1 for the next too, the first z (5 bits), 1 for the next too; 0xFFFF: not worked out yet */
  uint16_t *vc = (uint16_t *)((uint8_t *)pt_scratch + ((PT_MAX_NCOL + 2) & ~1));
  memset(vc, 0xFF, sizeof(uint16_t) * p->nv);
  uint16_t at[256];                 /* each cell's triangles kept, then where they go */
  memset(at, 0, sizeof(uint16_t) * (size_t)(ncell + 1));
  uint8_t key[PT_CACHE];             /* the cells of those kept */
  int nkept = 0;
  pt_reader r = pt_col_reader(p);
  const uint8_t *heads = pt_blob + p->col, *stream = r.p;
  int next = 0;
  for (int ti = 0; ti < p->ncol; ti++) {
    if (ti % PT_BLK == 0) {
      /* (a block of triangles none of which is in the query's cells: skipped) */
      uint32_t hb = (uint32_t)(ti / PT_BLK) * 48u;
      int bx0 = (int)pt_bits(heads, hb + 28, 5), bx1 = (int)pt_bits(heads, hb + 33, 5);
      int bz0 = (int)pt_bits(heads, hb + 38, 5), bz1 = (int)pt_bits(heads, hb + 43, 5);
      if (bx1 < gx0 || bx0 > gx1 || bz1 < gz0 || bz0 > gz1) {
        int e = ti + PT_BLK < p->ncol ? ti + PT_BLK : p->ncol;
        memset(first + ti, 255, (size_t)(e - ti));
        ti = e - 1;
        continue;
      }
      r.p = stream, r.bit = pt_bits(heads, hb, 16), next = (int)pt_bits(heads, hb + 16, 12);
    }
    int32_t v[3][3];
    int k0 = pt_vnum(&r, &next, PT_KCOL), k1 = pt_vnum(&r, &next, PT_KCOL), k2 = pt_vnum(&r, &next, PT_KCOL);
    first[ti] = 255;
    if (ti < 32 && !(mask & (1u << ti))) continue;
    /* (the cells of the box round it: those of its corners' smallest and largest x and z) */
    int kk[3] = {k0, k1, k2}, c[3];
    for (int k = 0; k < 3; k++) {
      if (vc[kk[k]] == 0xFFFF) {
        int32_t q[3];
        pt_vertex(p, (uint32_t)kk[k], q);
        int xl = cell_lo(q[0], p->lo[0], p->gx), xh = cell_hi(q[0], p->lo[0], p->gx);
        int zl = cell_lo(q[2], p->lo[2], p->gz), zh = cell_hi(q[2], p->lo[2], p->gz);
        vc[kk[k]] = (uint16_t)(xl | (xh - xl) << 5 | zl << 6 | (zh - zl) << 11);
      }
      c[k] = vc[kk[k]];
    }
    int x0 = 31, x1 = 0, z0 = 31, z1 = 0;
    for (int k = 0; k < 3; k++) {
      int xl = c[k] & 31, xh = xl + (c[k] >> 5 & 1), zl = c[k] >> 6 & 31, zh = zl + (c[k] >> 11 & 1);
      if (xl < x0) x0 = xl;
      if (xh > x1) x1 = xh;
      if (zl < z0) z0 = zl;
      if (zh > z1) z1 = zh;
    }
    if (x1 < gx0 || x0 > gx1 || z1 < gz0 || z0 > gz1) continue;
    pt_vertex(p, (uint32_t)k0, v[0]), pt_vertex(p, (uint32_t)k1, v[1]), pt_vertex(p, (uint32_t)k2, v[2]);
    v3 w[3];
    for (int k = 0; k < 3; k++)
      w[k] = vadd(orient_apply(o, V3((float)v[k][0] / PT_FIX, (float)v[k][1] / PT_FIX, (float)v[k][2] / PT_FIX)), o0);
    v3 nn = vcross(vsub(w[1], w[0]), vsub(w[2], w[0]));
    float x0w = pt_minf(w[0].x, pt_minf(w[1].x, w[2].x)), x1w = pt_maxf(w[0].x, pt_maxf(w[1].x, w[2].x));
    float y0w = pt_minf(w[0].y, pt_minf(w[1].y, w[2].y)), y1w = pt_maxf(w[0].y, pt_maxf(w[1].y, w[2].y));
    float z0w = pt_minf(w[0].z, pt_minf(w[1].z, w[2].z)), z1w = pt_maxf(w[0].z, pt_maxf(w[1].z, w[2].z));
    if (x0w > g->hi.x || x1w < g->lo.x || y0w > g->hi.y || y1w < g->lo.y || z0w > g->hi.z || z1w < g->lo.z) continue;
    float ln = vlen(nn);
    if (!(ln > 1e-9f)) continue;
    int cc = ((z0 > gz0 ? z0 : gz0) - gz0) * qw + ((x0 > gx0 ? x0 : gx0) - gx0);
    first[ti] = (uint8_t)cc;
    /* (kept at once, by number; put in their cells' order below) */
    int slot = g->n + nkept++;
    if (slot < g->max && nkept <= PT_CACHE) {
      wtri *t = &g->out[slot];
      t->a = w[0], t->b = w[1], t->c = w[2];
      t->n = vmul(nn, 1.0f / ln);
      t->d = vdot(t->n, w[0]);
      key[slot - g->n] = (uint8_t)cc;
    }
    at[cc + 1]++;
  }
  if (!nkept) return;
  int n0 = g->n;
  if (n0 + nkept <= g->max && nkept <= PT_CACHE) {
    /* all kept: in their cells' order, each cell's by number (each one's place, then swapped into it) */
    uint8_t *dest = key;
    int start = 0;
    for (int c = 0; c < ncell; c++) {
      int k = at[c + 1];
      at[c + 1] = (uint16_t)start, start += k;
    }
    for (int j = 0; j < nkept; j++) dest[j] = (uint8_t)at[key[j] + 1]++;
    for (int j = 0; j < nkept; j++)
      while (dest[j] != j) {
        int d = dest[j];
        wtri t = g->out[n0 + d];
        g->out[n0 + d] = g->out[n0 + j], g->out[n0 + j] = t;
        dest[j] = dest[d], dest[d] = (uint8_t)d;
      }
    g->n = n0 + nkept;
    return;
  }
  /* (no room for all: each put where the cells' order has it, while there is room) */
  at[0] = (uint16_t)n0;
  for (int c = 0; c < ncell; c++) at[c + 1] = (uint16_t)(at[c + 1] + at[c]);
  for (int ti = 0; ti < p->ncol; ti++) {
    if (ti % PT_BLK == 0) {
      /* (a block with none kept: skipped) */
      int e = ti + PT_BLK < p->ncol ? ti + PT_BLK : p->ncol, j = ti;
      while (j < e && first[j] == 255) j++;
      if (j == e) {
        ti = e - 1;
        continue;
      }
      uint32_t hb = (uint32_t)(ti / PT_BLK) * 48u;
      r.bit = pt_bits(heads, hb, 16), next = (int)pt_bits(heads, hb + 16, 12);
    }
    int32_t v[3][3];
    int k0 = pt_vnum(&r, &next, PT_KCOL), k1 = pt_vnum(&r, &next, PT_KCOL), k2 = pt_vnum(&r, &next, PT_KCOL);
    if (first[ti] == 255) continue;
    int slot = at[first[ti]]++;
    if (slot >= g->max) continue;
    pt_vertex(p, (uint32_t)k0, v[0]), pt_vertex(p, (uint32_t)k1, v[1]), pt_vertex(p, (uint32_t)k2, v[2]);
    v3 w[3];
    for (int k = 0; k < 3; k++)
      w[k] = vadd(orient_apply(o, V3((float)v[k][0] / PT_FIX, (float)v[k][1] / PT_FIX, (float)v[k][2] / PT_FIX)), o0);
    wtri *t = &g->out[slot];
    v3 nn = vcross(vsub(w[1], w[0]), vsub(w[2], w[0]));
    t->a = w[0], t->b = w[1], t->c = w[2];
    t->n = vmul(nn, 1.0f / vlen(nn));
    t->d = vdot(t->n, w[0]);
  }
  g->n = at[ncell - 1] < g->max ? at[ncell - 1] : g->max;
}

static v3 mountain_point(int e, int k) {
  int s = W.mseg;
  float ang = (float)(e % s) / (float)s * 2.0f * PT_PI;
  float rad = W.mr + 100.0f * (float)k;
  float h = (float)W.mh[e % s][k] * (100.0f / 255.0f);
  return V3(W.mx + pt_cosf(ang) * rad, h, W.mz + pt_sinf(ang) * rad);
}

static void gather_mountains(gather_t *g) {
  float cx = (g->lo.x + g->hi.x) * 0.5f - W.mx, cz = (g->lo.z + g->hi.z) * 0.5f - W.mz;
  float half = pt_maxf(g->hi.x - g->lo.x, g->hi.z - g->lo.z) * 0.5f * 1.5f;
  float d = pt_sqrtf(cx * cx + cz * cz);
  if (d + half < W.mr || d - half > W.mr + 700.0f) return;
  float ang = pt_atan2f(cz, cx);
  if (ang < 0.0f) ang += 2.0f * PT_PI;
  int s = W.mseg;
  int e0 = (int)(ang / (2.0f * PT_PI) * (float)s);
  int k0 = ffloor((d - half - W.mr) / 100.0f), k1 = ffloor((d + half - W.mr) / 100.0f);
  if (k0 < 0) k0 = 0;
  if (k1 > 6) k1 = 6;
  for (int e = e0 - 1; e <= e0 + 1; e++) {
    int ee = (e + s) % s;
    for (int k = k0; k <= k1; k++) {
      v3 a = mountain_point(ee, k), b = mountain_point(ee + 1, k), c = mountain_point(ee + 1, k + 1),
         dd = mountain_point(ee, k + 1);
      add_tri(g, a, b, c);
      add_tri(g, a, c, dd);
    }
  }
}

int world_gather(v3 lo, v3 hi, wtri *out, int max) {
  gather_t g = {lo, hi, out, 0, max};
  world_query(lo, hi, gather_inst, &g);
  gather_mountains(&g);
  return g.n;
}

/* ------------------------------------------------------------------ start and detectors */
qt world_quat(int rot, int axis) {
  const int8_t *o = &pt_orient[axis * 36 + rot * 9];
  m3 m;
  for (int r = 0; r < 3; r++) m.r[r] = V3((float)o[r * 3], (float)o[r * 3 + 1], (float)o[r * 3 + 2]);
  return mat_quat(&m);
}

PT_COLD void world_start(v3 *pos, qt *rot) {
  pt_inst inst;
  world_inst(W.t->start, &inst);
  const pt_inst *in = &inst;
  const pt_part *p = &pt_parts[in->part];
  const float *st = p->extra != 255 ? pt_extras[p->extra].start : NULL;
  const int8_t *o = world_orient(in);
  /* the part's turn, then half a turn round y */
  m3 m;
  for (int r = 0; r < 3; r++) m.r[r] = V3(-(float)o[r * 3], (float)o[r * 3 + 1], -(float)o[r * 3 + 2]);
  *rot = mat_quat(&m);
  v3 off = st ? mrow(&m, V3(st[0], st[1], st[2])) : mrow(&m, V3(0.0f, 0.0f, 0.0f));
  *pos = vadd(world_origin(in), off);
}

PT_COLD void world_detector(int k, detector_t *d) {
  const pt_spec *s = &pt_specs[W.t->spec + k];
  pt_inst inst;
  world_inst(s->inst, &inst);
  const pt_inst *in = &inst;
  const pt_part *p = &pt_parts[in->part];
  const int8_t *o = world_orient(in);
  static const pt_extra none;
  const pt_extra *e = p->extra != 255 ? &pt_extras[p->extra] : &none;
  v3 c = V3(e->dc[0], e->dc[1], e->dc[2]), h = V3(e->ds[0] * 0.5f, e->ds[1] * 0.5f, e->ds[2] * 0.5f);
  box_apply(o, world_origin(in), vsub(c, h), vadd(c, h), &d->lo, &d->hi);
  d->order = s->order;
  d->rot = in->orient & 3, d->axis = (uint8_t)(in->orient >> 2);
  d->wide = pt_part_id[in->part] == 65 || pt_part_id[in->part] == 77;
  d->part = world_origin(in);
  (void)floordiv;
}

/* The world around the player: the block cache (see nb.h), filled from the
 * generator a chunk at a time with the player's edits on top, and its light.
 *
 * The cache moves in steps of 8 blocks (4 vertically) once the player comes
 * near an edge: what it still covers is moved, the rest is generated. */
#include <stdlib.h>
#include "nb.h"
#include "edits.h"

uint8_t vc[VCY * VCZ * VCX];
#if NB_DIMS
uint8_t vhi[(VCY * VCZ * VCX + 7) / 8];
#endif
uint8_t vl[VCY * VCZ * VCX];
uint8_t vbiome[VCZ * VCX];
uint8_t vtop[VCZ * VCX];
uint8_t vmac[MCY * MCZ * MCX];      /* the regions (nb.h) */
static uint8_t vgtop[VCZ * VCX];    /* per column: the generator's highest block (not air) */
int vc_x0, vc_y0, vc_z0;
static bool vc_valid;

/* one chunk of the generator's output; also the edit log's merge buffer */
static uint32_t slab32[16 * 16 * VCY / 4];
#define slab ((uint8_t *)slab32)

static inline int floordiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
static inline int ifloor(float v) { int i = (int)v; return v < (float)i ? i - 1 : i; }

/* light stops at opaque blocks; leaves and water let some through (1.8: opacity 1 and 3) */
static inline int opacity(int b) {
  if (blk_flags[b] & BF_OPAQUE) return 15;
  int m = blk_model[b];
  if (m == M_LEAVES || b == B_COBWEB) return 1;
  if (m == M_LIQUID) return 3;
  return 0;
}

/* ---------------------------------------------------------------- light */
/* Light in the box [x0,x1) x [y0,y1) x [z0,z1) of the cache, both kinds at
 * once. Sky light: 15 straight under the open sky; block light: what the
 * block gives (torch 14, lava and glowstone 15...). Then both spread sideways
 * and down, one level less a block (more through leaves and water), as
 * Minecraft's light does: in sweeps along each direction, twice. */
static void light_box(int x0, int y0, int z0, int x1, int y1, int z1) {
  if (x0 < 0) x0 = 0;
  if (z0 < 0) z0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > VCX) x1 = VCX;
  if (z1 > VCZ) z1 = VCZ;
  if (y1 > VCY) y1 = VCY;
  for (int z = z0; z < z1; z++)
    for (int x = x0; x < x1; x++) {
      int top = vtop[z * VCX + x] - vc_y0;   /* local y of the first sky-lit cell */
      int lvl = 15;
      for (int y = VCY - 1; y >= y0; y--) {
        int i = VC_I(x, y, z), b = VB(i);
        if (y < top) lvl = 0;
        else if (b != B_AIR) {
          lvl -= opacity(b);
          if (lvl < 0) lvl = 0;
        }
        if (y < y1) vl[i] = (uint8_t)(lvl | blk_light[b] << 4);
      }
    }
  /* any block light here or at the edges? if not, only sky light spreads, and cells already at
   * full sky light (most of the air) have nothing to gain */
  bool blk = false;
  for (int y = y0 > 0 ? y0 - 1 : 0; y < y1 + 1 && y < VCY && !blk; y++)
    for (int z = z0 > 0 ? z0 - 1 : 0; z < z1 + 1 && z < VCZ && !blk; z++) {
      const uint8_t *r = &vl[VC_I(0, y, z)];
      for (int x = x0 > 0 ? x0 - 1 : 0; x < x1 + 1 && x < VCX; x++)
        if (r[x] >> 4) {
          blk = true;
          break;
        }
    }
  for (int round = 0; round < 2; round++)
    for (int dir = 0; dir < 2; dir++) {
      int ys = dir ? y0 : y1 - 1, ye = dir ? y1 : y0 - 1, yi = dir ? 1 : -1;
      int zs = dir ? z1 - 1 : z0, ze = dir ? z0 - 1 : z1, zi = dir ? -1 : 1;
      int xs = dir ? x1 - 1 : x0, xe = dir ? x0 - 1 : x1, xi = dir ? -1 : 1;
      for (int y = ys; y != ye; y += yi)
        for (int z = zs; z != ze; z += zi)
          for (int x = xs; x != xe; x += xi) {
            int i = VC_I(x, y, z), cur = vl[i];
            if ((cur & 15) == 15 && !blk) continue;
            int op = opacity(VB(i));
            if (op >= 15) continue;
            /* the brightest neighbours (sky and block light apart), less what this cell takes */
            int ms = 0, mb = 0;
            if (x > 0 && x < VCX - 1 && z > 0 && z < VCZ - 1 && y > 0 && y < VCY - 1) {
              const uint8_t *c = &vl[i];
              int a = c[-1], b = c[1], d = c[-VCX], e = c[VCX], f = c[VCX * VCZ], g = c[-VCX * VCZ];
#define MX(p, q) ((p) > (q) ? (p) : (q))
              ms = MX(MX(MX(a & 15, b & 15), MX(d & 15, e & 15)), MX(f & 15, g & 15));
              if (blk) mb = MX(MX(MX(a >> 4, b >> 4), MX(d >> 4, e >> 4)), MX(f >> 4, g >> 4));
#undef MX
            } else {
              int n[6] = {x > 0 ? i - 1 : -1, x < VCX - 1 ? i + 1 : -1, z > 0 ? i - VCX : -1,
                          z < VCZ - 1 ? i + VCX : -1, y < VCY - 1 ? i + VCX * VCZ : -1, y > 0 ? i - VCX * VCZ : -1};
              for (int k = 0; k < 6; k++)
                if (n[k] >= 0) {
                  int v = vl[n[k]];
                  if ((v & 15) > ms) ms = v & 15;
                  if ((v >> 4) > mb) mb = v >> 4;
                }
            }
            int dec = op ? op : 1, bs = cur & 15, bb = cur >> 4;
            if (ms - dec > bs) bs = ms - dec;
            if (mb - dec > bb) bb = mb - dec;
            int nv = bs | bb << 4;
            if (nv != cur) vl[i] = (uint8_t)nv;
          }
    }
}

/* Blocks changed (placed, broken, water flowing, a tree growing) relight the box around
 * them, but once a frame, all together (world_light_flush): a light_box each was slow */
static int dirty[6];   /* the box to relight, x0 y0 z0 x1 y1 z1 (cache), empty if x0 >= x1 */
static void light_mark(int x0, int y0, int z0, int x1, int y1, int z1) {
  if (dirty[0] >= dirty[3]) {
    dirty[0] = x0, dirty[1] = y0, dirty[2] = z0, dirty[3] = x1, dirty[4] = y1, dirty[5] = z1;
    return;
  }
  if (x0 < dirty[0]) dirty[0] = x0;
  if (y0 < dirty[1]) dirty[1] = y0;
  if (z0 < dirty[2]) dirty[2] = z0;
  if (x1 > dirty[3]) dirty[3] = x1;
  if (y1 > dirty[4]) dirty[4] = y1;
  if (z1 > dirty[5]) dirty[5] = z1;
}
void world_light_flush(void) {
  if (dirty[0] >= dirty[3]) return;
  light_box(dirty[0], dirty[1], dirty[2], dirty[3], dirty[4], dirty[5]);
  dirty[0] = dirty[3] = 0;
}

/* ---------------------------------------------------------------- the empty regions */
static void mac_box(int x0, int y0, int z0, int x1, int y1, int z1) {
  for (int my = y0 >> 2; my <= (y1 - 1) >> 2 && my < MCY; my++)
    for (int mz = z0 >> 2; mz <= (z1 - 1) >> 2 && mz < MCZ; mz++)
      for (int mx = x0 >> 2; mx <= (x1 - 1) >> 2 && mx < MCX; mx++) {
        uint8_t any = 0;
        int top = 0;
        bool water = true;
        for (int y = my * 4; y < my * 4 + 4; y++)
          for (int z = mz * 4; z < mz * 4 + 4; z++) {
            const uint8_t *r = &vc[VC_I(mx * 4, y, z)];
            if (r[0] | r[1] | r[2] | r[3]) any = 1, top = y - my * 4 + 1;
#if NB_DIMS
            for (int k = 0; k < 4; k++) water = water && (r[k] == B_AIR || is_water(VB(VC_I(mx * 4 + k, y, z))));
#else
            for (int k = 0; k < 4; k++) water = water && (r[k] == B_AIR || is_water(r[k]));
#endif
          }
        vmac[(my * MCZ + mz) * MCX + mx] = (uint8_t)(!any ? 0 : (water ? 2 : 1) | top << 2);
      }
}

/* ---------------------------------------------------------------- filling */
/* the chunk (cx, cz) for the cache cells not already filled: x, z in the cache
 * box [nx0, nx1) x [nz0, nz1) (world), every y of the cache */
/* the chunk (cx, cz), rows [ylo, yhi) of the cache, for the columns of the
 * cache inside it; columns the old cache had (keep) keep the rows it had
 * (old bottom oy) */
#define BIT(set, i) ((set)[(i) >> 3] >> ((i) & 7) & 1)
static void fill_chunk(int cx, int cz, const uint8_t *keep, int oy, int ylo, int yhi, bool air) {
  int h = yhi - ylo;
#if NB_DIMS
  /* the slab's ninth bits, a bit a cell (on the stack: this is never under a frame's drawing) */
  uint8_t hb[16 * 16 * VCY / 8];
  memset(hb, 0, sizeof hb);
  if (air) memset(slab, B_AIR, (size_t)h * 256);
  else {
    gen_hi = hb;   /* (a stronghold's blocks past 255 come with their ninth bit) */
    dims_slab(cx, cz, vc_y0 + ylo, h, slab);
    gen_hi = NULL;
    for (int c = 0; c < h * 256; c++) {
      unsigned k = (unsigned)(slab[c] - GEN_CODE(0));
      if (k >= GC_N || (hb[c >> 3] >> (c & 7) & 1)) continue;
      int b = gen_code_block[k];
      slab[c] = (uint8_t)b;
      hb[c >> 3] |= (uint8_t)((b >> 8) << (c & 7));
    }
  }
  edits_apply9(cx, cz, vc_y0 + ylo, h, slab, hb);
#define SLAB_AT(c) (slab[c] | (hb[(c) >> 3] >> ((c) & 7) & 1) << 8)
#else
  if (air) memset(slab, B_AIR, (size_t)h * 256);   /* (rows above all it generates: only the edits) */
  else gen_slab(cx, cz, vc_y0 + ylo, h, slab);
  edits_apply(cx, cz, vc_y0 + ylo, h, slab);
#define SLAB_AT(c) (slab[c])
#endif
  for (int z = 0; z < 16; z++) {
    int lz = cz * 16 + z - vc_z0;
    if (lz < 0 || lz >= VCZ) continue;
    for (int x = 0; x < 16; x++) {
      int lx = cx * 16 + x - vc_x0;
      if (lx < 0 || lx >= VCX) continue;
      int col = lz * VCX + lx;
      bool old_col = keep && BIT(keep, col);
      for (int y = ylo; y < yhi; y++) {
        /* cells the old cache had are kept (their content is the same) */
        if (old_col && y + vc_y0 - oy >= 0 && y + vc_y0 - oy < VCY) continue;
        VSET(VC_I(lx, y, lz), SLAB_AT(((y - ylo) * 16 + z) * 16 + x));
      }
      if (!old_col) {
#if NB_DIMS
        vbiome[col] = (uint8_t)dims_biome(cx * 16 + x, cz * 16 + z);
        int gt = dims_top(cx * 16 + x, cz * 16 + z), lt = gt;
#else
        vbiome[col] = (uint8_t)gen_biome(cx * 16 + x, cz * 16 + z);
        int gt = gen_top(cx * 16 + x, cz * 16 + z), lt = gt;
#endif
        vgtop[col] = (uint8_t)gt;
        /* the sky light's top is the highest block that stops light: snow layers, flowers, tall
         * grass on top let it all through (else they and what they stand on were lit too dark) */
        for (int ly = gt - vc_y0; ly >= 0 && ly < VCY && opacity(VB(VC_I(lx, ly, lz))) == 0; ly--) lt--;
        int t = edits_top(cx * 16 + x, cz * 16 + z, lt + 1);
        vtop[col] = (uint8_t)(t < 0 ? 0 : t > 255 ? 255 : t);
#if NB_DIMS
        if (dim != DIM_OVERWORLD) vtop[col] = 255;   /* (no sky: no sky light) */
#endif
      }
    }
  }
}

static uint8_t kept[VCZ * VCX / 8];   /* columns the old cache covered (moved, not generated): a bit each */

/* Chunks still to generate after a move: the one under the player is made
 * at once, the others one a frame (world_follow), nearest first. Until then
 * their columns are air to look at and solid to everything that moves. */
#if NB_DIMS
static uint8_t vpend_bits[(VCZ * VCX + 7) / 8];   /* (a bit a column in NumBlocks.nwa: room for vhi) */
#define PEND(c) (vpend_bits[(c) >> 3] >> ((c) & 7) & 1)
#define PEND_SET(c, v) (vpend_bits[(c) >> 3] = (uint8_t)((vpend_bits[(c) >> 3] & ~(1 << ((c) & 7))) | (v) << ((c) & 7)))
#define PEND_CLEAR() memset(vpend_bits, 0, sizeof vpend_bits)
#else
static uint8_t vpend[VCZ * VCX];
#define PEND(c) (vpend[c])
#define PEND_SET(c, v) (vpend[c] = (v))
#define PEND_CLEAR() memset(vpend, 0, sizeof vpend)
#endif
typedef struct { int16_t cx, cz; int8_t ylo, yhi; } PendChunk;
static PendChunk pend[16];
static int npend, pend_oy;
static bool pend_any;

static void fill_pending(int k) {
  PendChunk p = pend[k];
  pend[k] = pend[--npend];
  fill_chunk(p.cx, p.cz, pend_any ? kept : NULL, pend_oy, p.ylo, p.yhi, false);
  int x0 = p.cx * 16 - vc_x0, z0 = p.cz * 16 - vc_z0;
  for (int z = z0 < 0 ? 0 : z0; z < z0 + 16 && z < VCZ; z++)
    for (int x = x0 < 0 ? 0 : x0; x < x0 + 16 && x < VCX; x++) PEND_SET(z * VCX + x, 0);
}

/* The chunks waiting to be made, meanwhile: the blocks about them carried on, not holes the sky shows
 * through (a whole stretch of ground blinked out and back as they were made, one a frame). A column the
 * cache kept gains rows: up to the generator's top its top row goes on up (above it, air), and its
 * bottom row goes on down (stone where that is open). A new column: the nearest column there is, on
 * the way to the player. */
static void stand_in(bool any, int oy, int px, int pz) {
  int lo = any ? oy - vc_y0 : VCY, hi = any ? lo + VCY : VCY;   /* (the rows the old cache had) */
  for (int col = 0; col < VCX * VCZ; col++) {
    if (!PEND(col) || !any || !BIT(kept, col)) continue;
    int lx = col % VCX, lz = col / VCX;
    if (lo > 0 && lo < VCY) {
      int b = VB(VC_I(lx, lo, lz));
      if (!(blk_flags[b] & BF_SOLID)) b = B_STONE;
      for (int y = 0; y < lo; y++) VSET(VC_I(lx, y, lz), b);
    }
    if (hi > 0 && hi < VCY) {
      int b = VB(VC_I(lx, hi - 1, lz));
      if (!(blk_flags[b] & BF_OPAQUE)) b = B_AIR;
      for (int y = hi; y < VCY; y++) VSET(VC_I(lx, y, lz), y + vc_y0 <= vgtop[col] ? b : B_AIR);
    }
  }
  int mx = px - vc_x0, mz = pz - vc_z0;   /* (the player's column: always made at once) */
  for (int col = 0; col < VCX * VCZ; col++) {
    if (!PEND(col) || (any && BIT(kept, col))) continue;
    /* towards the player until a column that is there */
    int lx = col % VCX, lz = col / VCX, sx = lx, sz = lz;
    for (int k = 0; k < VCX + VCZ; k++) {
      int s = sz * VCX + sx;
      if (!PEND(s) || (any && BIT(kept, s))) break;
      if (sx != mx && abs(sx - mx) >= abs(sz - mz)) sx += sx < mx ? 1 : -1;
      else if (sz != mz) sz += sz < mz ? 1 : -1;
      else break;
    }
    int s = sz * VCX + sx;
    for (int y = 0; y < VCY; y++) VSET(VC_I(lx, y, lz), VB(VC_I(sx, y, sz))), vl[VC_I(lx, y, lz)] = vl[VC_I(sx, y, sz)];
    vtop[col] = vtop[s], vbiome[col] = vbiome[s], vgtop[col] = vgtop[s];
  }
}

static void recenter(int nx0, int ny0, int nz0, int px, int pz) {
  world_light_flush();   /* (the blocks changed this frame lit where they are, before the cache moves) */
  edits_forget();
  bool was_valid = vc_valid;
  while (npend) fill_pending(0);   /* (a move before the last one finished: finish it first) */
  int dx = nx0 - vc_x0, dy = ny0 - vc_y0, dz = nz0 - vc_z0;
  bool any = vc_valid && dx > -VCX && dx < VCX && dz > -VCZ && dz < VCZ && dy > -VCY && dy < VCY;
  /* move what stays: in an order that never overwrites a cell before it is read */
  if (any) {
    int ys = dy >= 0 ? 0 : VCY - 1, ye = dy >= 0 ? VCY : -1, yi = dy >= 0 ? 1 : -1;
    int zs = dz >= 0 ? 0 : VCZ - 1, ze = dz >= 0 ? VCZ : -1, zi = dz >= 0 ? 1 : -1;
    int xs = dx >= 0 ? 0 : VCX - 1, xe = dx >= 0 ? VCX : -1, xi = dx >= 0 ? 1 : -1;
    for (int y = ys; y != ye; y += yi)
      for (int z = zs; z != ze; z += zi)
        for (int x = xs; x != xe; x += xi) {
          int sx = x + dx, sy = y + dy, sz = z + dz;
          if (sx < 0 || sx >= VCX || sy < 0 || sy >= VCY || sz < 0 || sz >= VCZ) continue;
          int d = VC_I(x, y, z), s = VC_I(sx, sy, sz);
          VSET(d, VB(s));
          vl[d] = vl[s];   /* (its light moves with it: only what is new is lit again) */
        }
    for (int z = zs; z != ze; z += zi)
      for (int x = xs; x != xe; x += xi) {
        int sx = x + dx, sz = z + dz;
        bool in = sx >= 0 && sx < VCX && sz >= 0 && sz < VCZ;
        int col = z * VCX + x;
        kept[col >> 3] = (uint8_t)((kept[col >> 3] & ~(1 << (col & 7))) | in << (col & 7));
        if (in) {
          vbiome[z * VCX + x] = vbiome[sz * VCX + sx];
          vtop[z * VCX + x] = vtop[sz * VCX + sx];
          vgtop[z * VCX + x] = vgtop[sz * VCX + sx];
        }
      }
  } else memset(kept, 0, sizeof kept);
  int oy = vc_y0;
  vc_x0 = nx0;
  vc_y0 = ny0;
  vc_z0 = nz0;
  pend_oy = any ? oy : vc_y0 + 100000;
  pend_any = any;
  int16_t lit[4][2];   /* chunks with new columns made now (their light: below) */
  int nlit = 0;
  for (int cz = floordiv(nz0, 16); cz <= floordiv(nz0 + VCZ - 1, 16); cz++)
    for (int cx = floordiv(nx0, 16); cx <= floordiv(nx0 + VCX - 1, 16); cx++) {
      /* what this chunk needs: new columns (every row), or only the new rows */
      bool cols = !any;
      for (int z = 0; z < 16 && !cols; z++)
        for (int x = 0; x < 16 && !cols; x++) {
          int lx = cx * 16 + x - vc_x0, lz = cz * 16 + z - vc_z0;
          if (lx >= 0 && lx < VCX && lz >= 0 && lz < VCZ && !BIT(kept, lz * VCX + lx)) cols = true;
        }
      int ylo = 0, yhi = VCY;
      bool air = false;
      if (!cols) {
        if (dy == 0) continue;
        if (dy > 0) ylo = VCY - dy;
        else yhi = -dy;
        /* new rows above everything the generator put in these columns: air, at once (going up a
         * hill, or falling from high up, moves the cache, and making every chunk again for its new
         * rows was slow) */
        air = true;
        for (int z = 0; z < 16 && air; z++)
          for (int x = 0; x < 16; x++) {
            int lx = cx * 16 + x - vc_x0, lz = cz * 16 + z - vc_z0;
            if (lx >= 0 && lx < VCX && lz >= 0 && lz < VCZ && vgtop[lz * VCX + lx] >= vc_y0 + ylo) {
              air = false;
              break;
            }
          }
      }
      /* the player's chunk (and any within 3 blocks of the player), or a first fill: now */
      bool near = px >= cx * 16 - 3 && px < cx * 16 + 19 && pz >= cz * 16 - 3 && pz < cz * 16 + 19;
      if (!was_valid || near || air || npend >= 16) {
        fill_chunk(cx, cz, any ? kept : NULL, pend_oy, ylo, yhi, air);
        if (cols && any && nlit < 4) lit[nlit][0] = (int16_t)cx, lit[nlit++][1] = (int16_t)cz;
        continue;
      }
      pend[npend++] = (PendChunk){(int16_t)cx, (int16_t)cz, (int8_t)ylo, (int8_t)yhi};
      for (int z = 0; z < 16; z++)
        for (int x = 0; x < 16; x++) {
          int lx = cx * 16 + x - vc_x0, lz = cz * 16 + z - vc_z0;
          if (lx < 0 || lx >= VCX || lz < 0 || lz >= VCZ) continue;
          PEND_SET(lz * VCX + lx, 1);
        }
    }
  stand_in(any, oy, px, pz);
  vc_valid = true;
  dirty[0] = dirty[3] = 0;
  /* The light: what was moved kept its own (a light_box of the whole cache took longer than a frame);
   * the rows that came in (and 4 more), and the chunks with new columns made now, lit again; the chunks
   * still to make are lit as they are made. A first fill, or a jump: all of it */
  if (!any) light_box(0, 0, 0, VCX, VCY, VCZ);
  else {
    if (dy > 0) light_box(0, VCY - dy - 4, 0, VCX, VCY, VCZ);
    else if (dy < 0) light_box(0, 0, 0, VCX, -dy + 4, VCZ);
    for (int k = 0; k < nlit; k++) {
      int x0 = lit[k][0] * 16 - vc_x0, z0 = lit[k][1] * 16 - vc_z0;
      light_box(x0 - 4, 0, z0 - 4, x0 + 20, VCY, z0 + 20);
    }
  }
  mac_box(0, 0, 0, VCX, VCY, VCZ);
}

void world_new(int64_t seed, const char *name) {
  gen_set_flat(world_type == WT_FLAT);
  gen_init(seed);
  edits_setup(name, slab32, sizeof slab32 / 4);
  edits_clear();
  vc_valid = false;
  npend = 0;
  PEND_CLEAR();
#if NB_DIMS
  gen_dim(dim);
  edits_dim(dim);
#endif
}

#if NB_DIMS
/* the player into another dimension: its generator and records; the cache is made again where the
 * player is next followed (all of it at once). false: the changes made here did not fit in storage */
bool world_dim(int d) {
  if (!edits_flush()) return false;
  dim = d;
  gen_init(world_seed);
  gen_dim(d);
  edits_dim(d);
  edits_clear();
  tick_forget();
  vc_valid = false;
  npend = 0;
  PEND_CLEAR();
  return true;
}

/* the cache around (x, y, z), every chunk of it made now (a dimension's first frame, or blocks to set
 * there) */
void world_finish(float x, float y, float z) {
  world_follow(x, y, z);
  while (npend) {
    int x0 = pend[0].cx * 16 - vc_x0, z0 = pend[0].cz * 16 - vc_z0;
    fill_pending(0);
    light_mark(x0 - 4, 0, z0 - 4, x0 + 20, VCY, z0 + 20);
    mac_box(x0 < 0 ? 0 : x0, 0, z0 < 0 ? 0 : z0, x0 + 16 > VCX ? VCX : x0 + 16, VCY, z0 + 16 > VCZ ? VCZ : z0 + 16);
  }
  world_light_flush();
}
#endif

/* Near a side of the cache the next move is coming: the chunks it will make there (one row of
 * them, 8 blocks in) need the terrain of the chunks around them, which takes most of making a
 * chunk. Made ahead, one chunk's a frame, the move's frames making the chunks are shorter. */
static void prepare_ahead(int lx, int lz) {
  int dx = lx >= 22 ? 1 : lx < 18 ? -1 : 0, dz = lz >= 22 ? 1 : lz < 18 ? -1 : 0;
  if (dx && dz) {   /* (one side at a time: the nearer) */
    if ((dx > 0 ? VCX - lx : lx) < (dz > 0 ? VCZ - lz : lz)) dz = 0;
    else dx = 0;
  }
  if (dx) {
    int cx = floordiv(dx > 0 ? vc_x0 + VCX : vc_x0 - 8, 16);
    for (int cz = floordiv(vc_z0, 16); cz <= floordiv(vc_z0 + VCZ - 1, 16); cz++)
      if (gen_prepare(cx, cz)) return;
  } else if (dz) {
    int cz = floordiv(dz > 0 ? vc_z0 + VCZ : vc_z0 - 8, 16);
    for (int cx = floordiv(vc_x0, 16); cx <= floordiv(vc_x0 + VCX - 1, 16); cx++)
      if (gen_prepare(cx, cz)) return;
  }
}

void world_follow(float x, float y, float z) {
  int px = ifloor(x), py = ifloor(y), pz = ifloor(z);
  int lx = px - vc_x0, ly = py - vc_y0, lz = pz - vc_z0;
  /* High above the ground (flying, falling) the cache goes down as far as it can with room above the
   * player to build: what is in sight below shows, and falling makes nothing for the air it passes */
  static bool high;
  int ground = vc_valid && (unsigned)lx < VCX && (unsigned)lz < VCZ ? vgtop[lz * VCX + lx] : py;
  if (py - ground > 10) high = true;
  if (py - ground < 6) high = false;
  int ny_high = (py + 8 - VCY) & ~3;
  bool ok = high ? ly >= 4 && ly < VCY - 4 && !(vc_y0 > ground - 4 && ny_high < vc_y0) : ly >= 8 && ly < VCY - 8;
  if (!(vc_valid && lx >= 12 && lx < VCX - 12 && lz >= 12 && lz < VCZ - 12 && ok)) {
    int nx0 = (px - VCX / 2) & ~7, nz0 = (pz - VCZ / 2) & ~7;
    int ny0 = high ? ny_high : (py - VCY / 2 + 2) & ~3;
    if (ny0 < 0) ny0 = 0;
    if (ny0 > WORLD_H - VCY) ny0 = WORLD_H - VCY;
    if (!vc_valid || nx0 != vc_x0 || ny0 != vc_y0 || nz0 != vc_z0) {
      recenter(nx0, ny0, nz0, px, pz);
      return;
    }
  }
  if (npend) {
    /* one waiting chunk a frame, the nearest first; then its light and empty regions */
    int best = 0, bd = 1 << 30;
    for (int k = 0; k < npend; k++) {
      int ddx = pend[k].cx * 16 + 8 - px, ddz = pend[k].cz * 16 + 8 - pz, d = ddx * ddx + ddz * ddz;
      if (d < bd) bd = d, best = k;
    }
    /* (the summaries of the chunks around it first, one a frame: making it all at once took a few frames' time) */
    if (gen_prepare(pend[best].cx, pend[best].cz)) {
      world_light_flush();
      return;
    }
    int x0 = pend[best].cx * 16 - vc_x0, z0 = pend[best].cz * 16 - vc_z0;
    fill_pending(best);
    light_mark(x0 - 4, 0, z0 - 4, x0 + 20, VCY, z0 + 20);
    mac_box(x0 < 0 ? 0 : x0, 0, z0 < 0 ? 0 : z0, x0 + 16 > VCX ? VCX : x0 + 16, VCY, z0 + 16 > VCZ ? VCZ : z0 + 16);
  } else prepare_ahead(lx, lz);
  world_light_flush();
}

bool world_pending(void) { return npend > 0; }

bool world_loaded(int x, int y, int z) {
  return (unsigned)(x - vc_x0) < VCX && (unsigned)(y - vc_y0) < VCY && (unsigned)(z - vc_z0) < VCZ;
}

int world_get(int x, int y, int z) {
  if (y < 0) return B_BEDROCK;
  if (!world_loaded(x, y, z)) return B_AIR;
  if (PEND((z - vc_z0) * VCX + x - vc_x0)) return B_STONE;   /* not made yet: nothing goes in */
  return VB(VC_I(x - vc_x0, y - vc_y0, z - vc_z0));
}

void world_set(int x, int y, int z, int b) {
  if (!world_loaded(x, y, z) || y < 0 || y >= WORLD_H) return;
  if (PEND((z - vc_z0) * VCX + x - vc_x0)) return;
  int lx = x - vc_x0, ly = y - vc_y0, lz = z - vc_z0;
  VSET(VC_I(lx, ly, lz), b);
  edits_put(x, y, z, b);
  /* the column's sky top, then the light around */
  int col = lz * VCX + lx, t = vtop[col];
#if NB_DIMS
  if (dim != DIM_OVERWORLD) t = -1;   /* (no sky) */
  else
#endif
  if (opacity(b) >= 15 && y + 1 > t) vtop[col] = (uint8_t)(y + 1);
  else if (y + 1 == t && opacity(b) < 15) {
    int ny = y;
    while (ny > vc_y0 && opacity(VB(VC_I(lx, ny - vc_y0 - 1, lz))) < 15) ny--;
    vtop[col] = (uint8_t)(ny > vc_y0 ? ny : 0);
  }
  light_mark(lx - 15, ly - 15, lz - 15, lx + 16, VCY, lz + 16);
  mac_box(lx, ly, lz, lx + 1, ly + 1, lz + 1);
}

/* Chunk.getPrecipitationHeight: the first y above the blocks rain lands on
 * (anything that stops movement, and liquids: not plants, torches, snow
 * layers or rails). Above the cache only the sky light's top is known. */
static bool stops_rain(int b) {
  switch (blk_model[b]) {
    case M_NONE: case M_CROSS: case M_TORCH: case M_LAYER: case M_VINE: case M_FLAT: case M_LADDER: return false;
    default: return true;
  }
}
int world_rain_top(int x, int z) {
  int lx = x - vc_x0, lz = z - vc_z0;
  if ((unsigned)lx >= VCX || (unsigned)lz >= VCZ) return 255;
  int col = lz * VCX + lx, t = vtop[col];
  if (PEND(col)) return 255;
  if (t > vc_y0 + VCY) return t;
  for (int y = VCY - 1; y >= 0 && y + vc_y0 >= t; y--)
    if (stops_rain(VB(VC_I(lx, y, lz)))) return y + vc_y0 + 1;
  return t;
}

/* the chunk buffer, free while a frame is drawn (the rain uses it) */
void *world_scratch(uint32_t n) { return n <= sizeof slab32 ? slab32 : NULL; }

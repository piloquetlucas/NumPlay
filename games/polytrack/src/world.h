/* The track as the physics and the picture see it (world.c): parts placed on the 5 m grid, their triangles near a
 * point, the start, the checkpoints and the finish, the ring of mountains. */
#ifndef PT_WORLD_H
#define PT_WORLD_H
#include "data.h"
#include "pt.h"

#define PT_PART_SIZE 5.0f
#define PT_CACHE 256            /* physics triangles kept around the car */

enum { ENV_SUMMER, ENV_WINTER, ENV_DESERT };

/* a triangle of the world, with its plane */
typedef struct {
  v3 a, b, c;
  v3 n;                         /* unit normal (front face: a, b, c counter-clockwise) */
  float d;                      /* n . a */
} wtri;

typedef struct {
  const pt_track *t;
  int id;
  /* the mountains: a ring round the track (main.bundle.js, createMountainVertices) */
  float mx, mz, mr;             /* centre and inner radius */
  int mseg;                     /* segments round */
  uint8_t mh[160][8];           /* heights, x 100/255 m */
  int nmh;
} world_t;

extern world_t W;

void world_load(int track);                       /* 0..PT_NTRACKS-1 */
int world_track_of(int id);                       /* the track with that official number (pt_track.id), or 0 */
void world_inst(int i, pt_inst *out);              /* i < W.t->ninst */
/* the bits of the data (data.bin): n (at most 25) from bit `bit` of p */
static inline uint32_t pt_bits(const uint8_t *p, uint32_t bit, int n) {
  const uint8_t *q = p + (bit >> 3);
  uint32_t w = (uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24;
  return (w >> (bit & 7)) & ((1u << n) - 1u);
}
static inline int32_t pt_coord(const pt_part *p, int a, uint32_t v) {
  return p->vpal[a] != 0xFFFF ? pt_vpal[p->vpal[a] + v] : p->org[a] + (int32_t)v;
}
/* a part's vertex k (1/256 m, part space) */
static inline void pt_vertex(const pt_part *p, uint32_t k, int32_t v[3]) {
  const uint8_t *b = pt_blob + p->pool;
  uint32_t bit = k * (uint32_t)(p->bx + p->by + p->bz);
  v[0] = pt_coord(p, 0, pt_bits(b, bit, p->bx));
  v[1] = pt_coord(p, 1, pt_bits(b, bit + p->bx, p->by));
  v[2] = pt_coord(p, 2, pt_bits(b, bit + p->bx + p->by, p->bz));
}
/* reading bit fields one after the other */
typedef struct { const uint8_t *p; uint32_t bit; } pt_reader;
static inline uint32_t pt_get(pt_reader *r, int n) {
  uint32_t v = pt_bits(r->p, r->bit, n);
  r->bit += (uint32_t)n;
  return v;
}
/* a vertex number in a list of triangles: 1, the next one not seen yet (*next, then one more); or 0 and how far
   back from the last new one, z: n zeros, a one, n bits of m, then k bits, z = (m + 2^n - 1) 2^k + the k bits */
static inline int pt_vnum(pt_reader *r, int *next, int k) {
  if (pt_get(r, 1)) return (*next)++;
  int n = __builtin_ctz(pt_bits(r->p, r->bit, 16) | 0x10000u);
  r->bit += (uint32_t)n + 1;
  uint32_t m = (1u << n) | pt_get(r, n);
  return *next - 1 - (int)(((m - 1u) << k) | pt_get(r, k));
}
/* (its second case: 0 read already) */
static inline int pt_vback(pt_reader *r, int next, int k) {
  int n = __builtin_ctz(pt_bits(r->p, r->bit, 16) | 0x10000u);
  r->bit += (uint32_t)n + 1;
  uint32_t m = (1u << n) | pt_get(r, n);
  return next - 1 - (int)(((m - 1u) << k) | pt_get(r, k));
}
/* a part's physics triangles, from the first (after the blocks' heads, PT_BLK) */
static inline pt_reader pt_col_reader(const pt_part *p) {
  pt_reader r = {pt_blob + p->col + 6u * (uint32_t)((p->ncol + PT_BLK - 1) / PT_BLK), 0};
  return r;
}
/* scratch room, shared by the picture (while it turns a piece of a part) and the physics (while it gathers) */
extern uint32_t pt_scratch[1536];
/* an instance's orientation (3x3, whole numbers) and its position (metres) */
const int8_t *world_orient(const pt_inst *in);
v3 world_origin(const pt_inst *in);
v3 world_apply(const pt_inst *in, v3 local);       /* part space -> world */
void world_box(const pt_inst *in, v3 *lo, v3 *hi); /* the instance's world box */
/* calls f for every instance in the track's 40 m cell c (0 .. gw gh - 1, x first), or whose box meets [lo, hi] */
void world_cell(int c, void (*f)(int i, const pt_inst *in, void *ctx), void *ctx);
void world_query(v3 lo, v3 hi, void (*f)(int i, const pt_inst *in, void *ctx), void *ctx);
/* physics triangles meeting the box (and the mountains near it); returns how many (at most max) */
int world_gather(v3 lo, v3 hi, wtri *out, int max);

/* the start: where the car is put and how it points */
void world_start(v3 *pos, qt *rot);
/* checkpoint detectors: n = pt_track.ncp, then nfin finishes */
typedef struct {
  v3 lo, hi;                    /* world box */
  uint16_t order;               /* 0xFFFF: a finish */
  uint8_t rot, axis, wide;
  v3 part;                      /* the part's position (metres) */
} detector_t;
void world_detector(int k, detector_t *d);
qt world_quat(int rot, int axis);
#endif

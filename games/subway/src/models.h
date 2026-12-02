/* Subway Surfers: what tools/apk.py makes from the game's package (data.c): skinned models and their animation
 * clips, the baked faces of trains, barriers and the city, pictures for the screens. */
#ifndef SS_MODELS_H
#define SS_MODELS_H
#include <stdint.h>
#include "r3d.h"

/* a model's corner where the skeleton is at rest: position (mm), its place in its part's picture (0..255 across it
 * and down it), its normal's x and y (x127; z = sqrt(1 - x^2 - y^2), negative with MV_NZ), and in bw the bones it
 * follows: b0, and b1 with weight w/32 (MV_W, MV_B0, MV_B1) */
typedef struct {
  int16_t x, y, z;
  uint8_t u, v;
  int8_t nx, ny;
  uint16_t bw;
} MV;
#define MV_NZ(bw) ((bw) >> 15)
#define MV_W(bw) ((bw) >> 10 & 31)
#define MV_B0(bw) ((bw) >> 5 & 31)
#define MV_B1(bw) ((bw) & 31)

/* triangles that share a picture (tex, or -1) and at most 255 corners */
typedef struct {
  uint16_t v0, nv, t0, nt;
  int16_t tex;
} MPart;

/* a skinned model: its corners follow skin bones; each skin bone is a bone of the rig, and ibind takes a corner
 * from where it is at rest into that bone's own space (metres) */
typedef struct {
  const MPart *parts;
  const MV *v;
  const Tri *t;                /* corners counted from the part's first */
  const uint16_t *pal;         /* the colours of the triangles that have no picture (RGB565) */
  const int16_t (*ibind)[12];   /* (turns x16384, places in 1/8192 metres: IB_TURN, IB_PLACE) */
  const uint8_t *bone;
  uint8_t nparts, nbones;
} Model;
#define IB_TURN (1 / 16384.0f)
#define IB_PLACE (1 / 8192.0f)

/* an animation clip of a rig: each bone's turn from its parent (a quaternion x127, its w >= 0 left out:
 * w = sqrt(1 - x^2 - y^2 - z^2)): in q, once for the bones that keep theirs, then every frame for the nturn that turn
 * (turn lists them, in order); its place from its parent (mm): at rest, the rig's t but where the clip's own differ
 * (fix: bone, x, y, z), and every frame for the moving ones (move lists them) mt, how far from that in steps of mscale
 * mm; fps4: frames in 4 seconds */
typedef struct {
  uint8_t nbones, nframes, loop, nmove, fps4, nturn, mscale, nfix;
  const int8_t *parent;
  const int8_t (*q)[3];
  const int16_t (*t)[3];
  const uint8_t *move;
  const int8_t (*mt)[3];
  const uint8_t *turn;
  const int16_t (*fix)[4];
} Clip;

/* a baked face's corner: where it is (cm) and its place in the model's texture (0..255 across it, and down it) */
typedef struct {
  int16_t x, y, z;
  uint8_t u, v;
} BCorner;
/* a model baked into faces, the most worth seeing first: each a convex polygon of BF_N(fn) corners (clockwise seen
 * from the front), the next BF_KEPT(fn) in c after the face before's (BF_PARA: a parallelogram, its last corner left
 * out: c0 + c2 - c1), and its picture's average colour when it has few holes (avg; 0: none; far away it is drawn
 * plain); box: its extent (cm) x0 y0 z0 x1 y1 z1 */
#define BF_PARA 0x80
#define BF_N(fn) ((fn) & 15)
#define BF_KEPT(fn) (BF_N(fn) - ((fn) >> 7))
typedef struct {
  const uint8_t *fn;
  const uint16_t *avg;
  const BCorner *c;
  uint16_t n;
  uint8_t tex, pad;
  int16_t box[6];
} BModel;

/* a button or panel for stretching round its corners: its corners' size, 16 colours and their alphas, and its
 * pixels (indices into them, two a byte: the first in the low 4 bits) */
typedef struct {
  uint8_t w, h, bx, by;
  const uint16_t *pal;
  const uint8_t *a;
  const uint8_t *px;
} Slice;

/* a picture for the screens: rows of pixels, each a byte (alpha 1..7 << 5 | colour), or a run: its length - 1 (0..31),
 * then that byte (alpha 0..7) */
typedef struct {
  uint8_t w, h;
  const uint16_t *pal;
  const uint16_t *rows;        /* where each row's runs start (h + 1) */
  const uint8_t *runs;
} Image;
#endif

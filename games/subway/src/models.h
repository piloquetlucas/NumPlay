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

/* an animation clip of a rig: each frame, every bone's turn from its parent (a quaternion x127, its w >= 0 left out:
 * w = sqrt(1 - x^2 - y^2 - z^2)); its place from its parent (mm): t for the bones that stay put, mt every frame for
 * the moving ones (move lists them); fps4: frames in 4 seconds */
typedef struct {
  uint8_t nbones, nframes, loop, nmove, fps4;
  const int8_t *parent;
  const int8_t (*q)[3];
  const int16_t (*t)[3];
  const uint8_t *move;
  const int16_t (*mt)[3];
} Clip;

/* a baked face's corner: where it is (cm) and its place in the model's texture (0..255 across it, and down it) */
typedef struct {
  int16_t x, y, z;
  uint8_t u, v;
} BCorner;
/* a baked face: a convex polygon of n corners (clockwise seen from the front), the next ones after the face before's,
 * and its picture's average colour when it has few holes (0: none; far away it is drawn plain) */
typedef struct {
  uint16_t avg;
  uint8_t n;
} BFace;

/* a model baked into faces, the most worth seeing first; box: its extent (cm) x0 y0 z0 x1 y1 z1 */
typedef struct {
  const BFace *f;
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

/* a picture for the screens: rows of runs of (count, alpha 0..7 << 5 | colour) */
typedef struct {
  uint8_t w, h;
  const uint16_t *pal;
  const uint16_t *rows;        /* where each row's runs start (h + 1) */
  const uint8_t *runs;
} Image;
#endif

/* PolyTrack's data, made by tools/shrink.py from what tools/pack.py makes of Kodub's web build of
 * PolyTrack 0.6.3: 3 of the official tracks, the parts they use (their physics exactly as the game's,
 * their picture simplified, and far off each track made one simpler mesh), the car, the materials. Do not
 * edit. */
#ifndef PT_DATA_H
#define PT_DATA_H
#include <stdint.h>

#define PT_FIX 256   /* vertex units a metre */
#define PT_FAR_Q 4   /* the far picture: vertex units a metre; FAR_KV in its vertices' codes */
#define PT_FAR_KV 3
/* a 20 m piece of a part's picture: at pt_blob + off, nv vertex numbers (ib bits, the part's), then ntri
   triangles: three numbers into those (world.h: pt_vnum), then 1 for the material before or 0 and the
   material (5 bits) */
typedef struct { uint32_t off; uint16_t ntri; uint8_t nv, pad; int16_t box[6]; } pt_chunk;
typedef struct {
  uint32_t pool;               /* its nv vertices at pt_blob + pool: x, y, z of bx, by, bz bits, from org, */
  uint32_t col;                /* or numbers in pt_vpal + vpal (vpal not 0xFFFF); its ncol physics */
  uint16_t nv, ncol;           /* triangles at pt_blob + col, after their blocks (PT_BLK): 3 vertex
                               numbers each (world.h: pt_vnum) */
  int16_t org[3];
  uint16_t vpal[3];
  int16_t lo[3], hi[3];        /* its box; its physics' 5 m grid (gx by gz) starts at lo */
  uint8_t bx, by, bz, ib;
  uint16_t chunk;
  uint8_t nchunk, gx, gz;
  uint8_t simple;              /* one mesh for all: faces can be hidden per instance (pt_masks) */
  uint8_t det;                 /* 1 checkpoint, 2 finish */
  uint8_t custom;              /* takes the custom block colours */
  uint8_t extra;               /* its detector and start in pt_extras, or 255 */
} pt_part;
typedef struct {
  float dc[3], ds[3];          /* its detector box */
  float start[3];              /* a start: where the car goes */
} pt_extra;
typedef struct { int16_t x, z; uint8_t part, orient, color, y, mask, pad; } pt_inst;
extern const uint8_t pt_blob[];   /* data.bin (data.S) */
typedef struct { uint16_t inst, order; } pt_spec;
typedef struct {
  const char *name;
  uint8_t id;                  /* the track's number among the 17 official ones (the saves' slots) */
  uint8_t env, sun;
  uint32_t inst;               /* ninst parts placed at pt_blob + inst, cell by cell (pt_tcells): */
  uint16_t ninst, mask, cell, pal;   /* x, z (from the cell's corner, + dx0, dz0), y, the part, turn and */
  uint8_t w[7];                /* colour (pt_tpal + pal: npp parts, npo turns, the colours), the hidden */
  uint8_t npp, npo;            /* faces (pt_masks + mask): w[] bits each */
  int8_t dx0, dz0;
  int16_t gx0, gz0; uint8_t gw, gh, reach;
  uint16_t spec; uint8_t ncp, nfin, norders;
  uint16_t start;
  int16_t bx0, bx1, bz0, bz1;
  uint32_t thumb; uint8_t tw, th;
  uint32_t far;                /* its far picture: nfar pieces at pt_blob + far (render.c: far_piece), their */
  uint16_t nfar, fkey;         /* colours fkb bits each, from pt_farkey + fkey (material | colour << 8) */
  uint8_t fkb;
} pt_track;

#define PT_NPARTS 65
#define PT_NTRACKS 3
#define PT_NOFFICIAL 17       /* the official tracks (the saves keep a place for each) */
#define PT_MAX_NCOL 1278        /* physics triangles in a part, at most */
#define PT_MAX_NV 717          /* vertices in a part, at most */
#define PT_KCOL 3             /* the vertex numbers' codes (world.h: pt_vnum) */
#define PT_KREN 2
#define PT_BLK 32             /* physics triangles in a block: its 48 bits at pt_part.col: where it starts
                              (16), the next new vertex there (12), its cells x0, x1, z0, z1 (5 each) */
#define PT_BLOB_SIZE 94955       /* data.bin: its bit fields, then 5 bytes (each is read 4 or 5 bytes at a time) */
#define PT_NMAT 21
#define PT_M_ROAD 0
#define PT_M_ROAD_EDGE_RED 1
#define PT_M_ROAD_EDGE_WHITE 2
#define PT_M_ROAD_BARRIER 3
#define PT_M_FINISH_WHITE 4
#define PT_M_FINISH_BLACK 5
#define PT_M_FINISH 6
#define PT_M_START_LINE 7
#define PT_M_CHECKPOINT 8
#define PT_M_PLANE_WALL 9
#define PT_M_PLANE_WALL_DETAIL 10
#define PT_M_BLOCK_SURFACE 11
#define PT_M_PILLAR 12
#define PT_M_PILLAR_EDGE 13
#define PT_M_WALL_TRACK 14
#define PT_M_WALL_TRACK_BOTTOM 15
#define PT_M_WALL_TRACK_SIDES 16
#define PT_M_SIGN_RED 17
#define PT_M_SIGN_BLACK 18
#define PT_M_SIGN_YELLOW 19
#define PT_M_ROAD_EDGE 20
#define PT_CM_MAIN 0
#define PT_CM_STRIPE 1
#define PT_CM_AIRINTAKE 2
#define PT_CM_METAL 3
#define PT_CM_BRAKELIGHT 4
#define PT_CM_TIRE 5
#define PT_CM_RIM 6
#define PT_BODY_NV 98
#define PT_BODY_NT 167
#define PT_WHEEL_NV 42
#define PT_WHEEL_NT 80
#define PT_EXTRA_NV 84
#define PT_EXTRA_NT 132
#define PT_HULL_N 12
#define PT_MOUNTAIN_N 128
extern const pt_chunk pt_chunks[93];
extern const pt_part pt_parts[PT_NPARTS];
extern const pt_extra pt_extras[8];
extern const uint8_t pt_part_id[65];
extern const int16_t pt_vpal[1258];
extern const uint32_t pt_masks[214];
extern const uint16_t pt_tcells[611];
extern const uint8_t pt_tpal[125];
extern const pt_spec pt_specs[10];
extern const uint16_t pt_farkey[28];
extern const pt_track pt_tracks[PT_NTRACKS];
extern const int8_t pt_orient[216];
extern const uint16_t pt_envmat[189];
extern const uint16_t pt_custom[27];
extern const uint16_t pt_carmat[15];
extern const int16_t pt_body_v[294];
extern const uint8_t pt_body_t[668];
extern const int16_t pt_wheel_v[126];
extern const uint8_t pt_wheel_t[320];
extern const int16_t pt_extra_v[252];
extern const uint8_t pt_extra_t[528];
extern const float pt_hull[12][3];
extern const float pt_mountain[128];
#endif

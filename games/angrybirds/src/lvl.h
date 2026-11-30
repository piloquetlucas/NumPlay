/* Angry Birds: a level's stream (tools/levels.py) read back, and its scenery and ground worked out (lvl.c). */
#ifndef AB_LVL_H
#define AB_LVL_H
#include <stdbool.h>
#include <stdint.h>
#include "res.h"

typedef struct {
  float x, y;               /* meters */
  float deg;                /* degrees (0 to 360) */
  uint8_t type, scenery;    /* scenery: drawn as placed, its body in the ground's rectangles */
  uint8_t quarter, pad;     /* the nearest quarter turn */
} LObj;
typedef struct {
  uint8_t kind, flags;
  uint16_t a, b;
  float f[8];               /* x1, y1, x2, y2, motor speed, max torque, lower and upper limits */
  uint32_t timer;
} LJoint;
typedef struct {
  float x0, y0, x1, y1;
  int material;
} LRect;
typedef struct {
  int n, birds, joints, rects;
  float cam[8];
  LObj *obj;
  LJoint *joint;
  LRect *rect;
} Level;

/* the memory level_read needs at most (for the objects, joints, rectangles and the coder's numbers) */
#define LEVEL_SCRATCH (MAX_OBJECTS * (int)sizeof(LObj) + MAX_JOINTS * (int)sizeof(LJoint) + \
                       MAX_SCENERY * (int)sizeof(LRect) + LVL_PROBS * 2 + 64)
#define LVL_PROBS (12 * 133 + 16)
/* the level, in mem (4-byte aligned, `size` bytes); false: a damaged stream */
bool level_read(int level, void *mem, int size, Level *out);
/* (any bytes: a damaged stream is turned down or read as some level, never read past) */
bool level_read_stream(const uint8_t *s, uint32_t len, void *mem, int size, Level *out);
#endif

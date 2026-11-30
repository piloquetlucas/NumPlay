/* A level's stream read back (lvl.h): LZMA's adaptive binary range coder, the numbers as tools/rc.py and
 * tools/levels.py code them (each line here mirrors one there), then the scenery and the ground's rectangles as
 * tools/pack.py found them. */
#include <math.h>
#include <string.h>
#include "lvl.h"

enum { K_COUNT, K_CAM, K_TYPE0, K_TYPE1, K_DX0, K_DX1, K_DY0, K_DY1, K_DA, K_JOINT, K_JXY, K_JIDX };
#define CTX 133
#define QUARTERS (12 * CTX)

typedef struct {
  const uint8_t *p, *end;
  uint32_t range, code;
  uint16_t *prob;
  bool bad;   /* a number longer than any the coder writes */
} Rc;

static uint32_t rc_byte(Rc *r) { return r->p < r->end ? *r->p++ : 0; }
static void rc_norm(Rc *r) {
  if (r->range < (1u << 24)) r->range <<= 8, r->code = r->code << 8 | rc_byte(r);
}
static int rc_bit(Rc *r, int i) {
  uint32_t p = r->prob[i], bound = (r->range >> 11) * p;
  int b;
  if (r->code < bound) {
    r->range = bound;
    r->prob[i] = (uint16_t)(p + ((2048 - p) >> 5));
    b = 0;
  } else {
    r->code -= bound, r->range -= bound;
    r->prob[i] = (uint16_t)(p - (p >> 5));
    b = 1;
  }
  rc_norm(r);
  return b;
}
static uint32_t rc_direct(Rc *r, int n) {
  uint32_t v = 0;
  while (n--) {
    r->range >>= 1;
    uint32_t b = r->code >= r->range;
    if (b) r->code -= r->range;
    v = v << 1 | b;
    rc_norm(r);
  }
  return v;
}
static int rc_tree(Rc *r, int base, int n) {
  int node = 1;
  for (int k = 0; k < n; k++) node = node * 2 + rc_bit(r, base + node);
  return node - (1 << n);
}
static uint32_t rc_u(Rc *r, int ctx) {
  int base = ctx * CTX, n = rc_tree(r, base, 5);
  if (n < 2) return (uint32_t)n;
  if (n > 24) {
    r->bad = true;
    return 0;
  }
  int m = n - 1, node = 1;
  uint32_t v = 1;
  for (int j = 0; j < 2 && j < m; j++) {
    int b = rc_bit(r, base + 32 + n * 4 + node);
    node = node * 2 + b, v = v * 2 + (uint32_t)b;
  }
  if (m > 2) v = v << (m - 2) | rc_direct(r, m - 2);
  return v;
}
static int32_t rc_s(Rc *r, int ctx) {
  int32_t v = (int32_t)rc_u(r, ctx);
  if (v && rc_bit(r, ctx * CTX + 32 + 100)) v = -v;
  return v;
}

/* a rectangle shape (tools/shrink.py is_rect): its half width and height */
static bool rect_shape(const Shape *s, float *hw, float *hh) {
  if (s->kind != 1 || s->n != 4) return false;
  float w = s->v[0], h = s->v[3];
  if (!(w > 0 && h > 0)) return false;
  const float want[8] = {w, -h, w, h, -w, h, -w, -h};
  for (int k = 0; k < 8; k++)
    if (s->v[k] != want[k]) return false;
  *hw = w, *hh = h;
  return true;
}

static void ground(Level *L) {
  /* static, unbreakable, square-cornered blocks no joint holds: one body of merged rectangles */
  L->rects = 0;
  for (int i = 0; i < L->n - L->birds; i++) {
    LObj *o = &L->obj[i];
    const Type *t = res_type(o->type);
    const Material *m = res_material(t->material);
    float hw, hh;
    if (!m->is_static || !(m->defense < 0) || (t->cls != C_STATICBLOCK && t->cls != C_BLOCK)) continue;
    if (!rect_shape(res_shape(t->shape), &hw, &hh) || !o->scenery) continue;
    bool jointed = false;
    for (int k = 0; k < L->joints; k++) jointed |= L->joint[k].a == i || L->joint[k].b == i;
    if (jointed || L->rects >= MAX_SCENERY) {
      o->scenery = 0;
      continue;
    }
    if (o->quarter & 1) {
      float s = hw;
      hw = hh, hh = s;
    }
    L->rect[L->rects++] = (LRect){o->x - hw, o->y - hh, o->x + hw, o->y + hh, t->material};
    o->scenery = 2;
  }
  for (int i = 0; i < L->n; i++) L->obj[i].scenery = L->obj[i].scenery == 2;   /* (the candidates left: not) */
  /* merged where two of one material share a whole side, as long as any can be */
  const float eps = 2e-3f;
  int n = L->rects;
  bool changed = true;
  uint8_t dead[MAX_SCENERY + 1];
  memset(dead, 0, sizeof dead);
  while (changed) {
    changed = false;
    for (int i = 0; i < n; i++) {
      if (dead[i]) continue;
      LRect *a = &L->rect[i];
      for (int j = i + 1; j < n; j++) {
        LRect *b = &L->rect[j];
        if (dead[j] || a->material != b->material) continue;
        if (fabsf(a->y0 - b->y0) < eps && fabsf(a->y1 - b->y1) < eps && b->x0 <= a->x1 + eps && a->x0 <= b->x1 + eps) {
          a->x0 = fminf(a->x0, b->x0), a->x1 = fmaxf(a->x1, b->x1);
        } else if (fabsf(a->x0 - b->x0) < eps && fabsf(a->x1 - b->x1) < eps && b->y0 <= a->y1 + eps &&
                   a->y0 <= b->y1 + eps) {
          a->y0 = fminf(a->y0, b->y0), a->y1 = fmaxf(a->y1, b->y1);
        } else {
          continue;
        }
        dead[j] = 1;
        changed = true;
      }
    }
  }
  int m = 0;
  for (int i = 0; i < n; i++)
    if (!dead[i]) L->rect[m++] = L->rect[i];
  L->rects = m;
}

bool level_read(int level, void *mem, int size, Level *out) {
  uint32_t len;
  const uint8_t *s = res_level_stream(level, &len);
  return level_read_stream(s, len, mem, size, out);
}

bool level_read_stream(const uint8_t *s, uint32_t len, void *mem, int size, Level *out) {
  uint8_t *at = (uint8_t *)mem;
  if (size < LEVEL_SCRATCH) return false;
  Level *L = out;
  L->obj = (LObj *)(void *)at, at += MAX_OBJECTS * sizeof(LObj);
  L->joint = (LJoint *)(void *)at, at += MAX_JOINTS * sizeof(LJoint);
  L->rect = (LRect *)(void *)at, at += MAX_SCENERY * sizeof(LRect);
  Rc r = {s, s + len, 0xFFFFFFFFu, 0, (uint16_t *)(void *)at, false};
  for (int k = 0; k < LVL_PROBS; k++) r.prob[k] = 1024;
  for (int k = 0; k < 4; k++) r.code = r.code << 8 | rc_byte(&r);
  L->n = (int)rc_u(&r, K_COUNT), L->birds = (int)rc_u(&r, K_COUNT), L->joints = (int)rc_u(&r, K_COUNT);
  if (L->n > MAX_OBJECTS || L->birds > L->n || L->birds < 1 || L->joints > MAX_JOINTS) return false;
  int32_t box[8];
  for (int k = 0; k < 4; k++) box[k] = rc_s(&r, K_CAM);
  for (int k = 0; k < 4; k++) box[4 + k] = box[k] + rc_s(&r, K_CAM);
  if (r.bad) return false;
  for (int c = 0; c < 2; c++) {
    const int32_t *b = box + 4 * c;
    L->cam[4 * c] = b[0] / 100.0f, L->cam[4 * c + 1] = b[1] / 100.0f;
    L->cam[4 * c + 2] = (b[0] + b[2]) / 100.0f, L->cam[4 * c + 3] = (b[1] + b[3]) / 100.0f;
  }
  uint8_t mtf[TYPE_COUNT];
  memcpy(mtf, res_section(D_TYPE_ORDER, 0), TYPE_COUNT);
  int32_t px = 0, py = 0;
  uint32_t last_rank = 1;
  int last_q = 0;
  for (int i = 0; i < L->n; i++) {
    uint32_t rank = rc_u(&r, last_rank == 0 ? K_TYPE0 : K_TYPE1);
    if (rank >= TYPE_COUNT) return false;
    uint8_t t = mtf[rank];
    memmove(mtf + 1, mtf, rank);
    mtf[0] = t;
    px += rc_s(&r, rank == 0 ? K_DX0 : K_DX1);
    py += rc_s(&r, rank == 0 ? K_DY0 : K_DY1);
    if (r.bad || px < -(1 << 24) || px > 1 << 24 || py < -(1 << 24) || py > 1 << 24) return false;
    LObj *o = &L->obj[i];
    o->type = t;
    o->x = (float)(px * LEVEL_Q) / 1000.0f, o->y = (float)(py * LEVEL_Q) / 1000.0f;
    o->deg = 0, o->quarter = 0, o->scenery = 0;
    if (i < L->n - L->birds) {
      int q = rc_tree(&r, QUARTERS + 4 * last_q, 2);
      int32_t off = rc_s(&r, K_DA);
      if (off < -9000 || off > 9000) return false;
      int32_t c = (q * 9000 + off) % 36000;
      if (c < 0) c += 36000;
      o->deg = c / 100.0f, o->quarter = (uint8_t)q;
      o->scenery = off >= -1 && off <= 1;   /* (a candidate: ground() decides) */
      last_q = q;
    }
    last_rank = rank;
  }
  for (int k = 0; k < L->joints; k++) {
    LJoint *j = &L->joint[k];
    j->kind = (uint8_t)rc_u(&r, K_JOINT), j->flags = (uint8_t)rc_u(&r, K_JOINT);
    j->a = (uint16_t)rc_u(&r, K_JIDX), j->b = (uint16_t)rc_u(&r, K_JIDX);
    for (int c = 0; c < 4; c++) j->f[c] = (float)rc_s(&r, K_JXY) / 1000.0f;
    uint32_t mask = rc_u(&r, K_JOINT);
    for (int c = 0; c < 4; c++) {
      uint32_t v = mask >> c & 1 ? rc_direct(&r, 32) : 0;
      memcpy(&j->f[4 + c], &v, 4);
    }
    j->timer = rc_u(&r, K_JOINT);
  }
  if (r.bad || r.p > r.end + 4) return false;
  ground(L);
  return true;
}

/* Among Us: the ship around the player: the floor, doors, vents, bodies and players in depth order (objects in
 * front drawn again over whoever is behind them), then the dark outside the player's light. */
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "game.h"
#include "gfx.h"
#include "view.h"
#include "world.h"

View view;
int kill_target(int i);
int console_use(int i, int c);
int hud_action(int *what);

/* the consoles the player can use from here (outlined), and the one OK would use (lit too) */
static uint8_t usable[8];
static int nusable, main_cons;

/* ---- the camera: the ship's pixels at the screen's top-left ---- */

static inline int sx_of(float x) { return (int)floorf(x * PX_PER_UNIT + SHIP_OX) - view.cx; }
static inline int sy_of(float y) { return (int)floorf(-y * PX_PER_UNIT + SHIP_OY) - view.cy; }

/* ---- the floor ---- */

static void draw_tiles(void) {
  /* space and its stars, then the ship over them (its texels of colour 0 are space) */
  gfx_fill(0, gfx_y0, SCREEN_W, BAND, 0, 256);
  int y0 = gfx_y0 + view.cy;
  for (int ty = y0 >> 4; ty <= (y0 + BAND - 1) >> 4; ty++)
    for (int tx = view.cx >> 4; tx <= (view.cx + SCREEN_W - 1) >> 4; tx++) {
      uint32_t h = (uint32_t)tx * 73856093u ^ (uint32_t)ty * 19349663u;
      h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
      if (h & 3) continue;
      int x = tx * 16 + (int)(h >> 8 & 15) - view.cx, y = ty * 16 + (int)(h >> 12 & 15) - view.cy;
      if (x >= 0 && x < SCREEN_W && y >= gfx_y0 && y < gfx_y0 + BAND)
        gfx_band[(y - gfx_y0) * SCREEN_W + x] = (h >> 20 & 1) ? 0xFFFF : 0x8C71;
    }
  const uint16_t *pal = ship_head()->pal;
#if SHIP_S == 2
  /* texels of 2 x 2 pixels: both rows of a texel drawn at once when the band holds them; a texel two pixels in one
   * word when they line up with the words */
  uint32_t pal32[SHIP_COLORS];
  for (int i = 0; i < SHIP_COLORS; i++) pal32[i] = pal[i] * 0x10001u;
  int tx0 = fdiv(view.cx, 2), odd = view.cx - tx0 * 2;   /* (odd: the first texel shows its right pixel only) */
  int bx0 = fdiv(tx0, SHIP_BLOCK) - ship_view.bx0;
  bool words = !odd && !((uintptr_t)gfx_band & 3);
  for (int r = 0; r < BAND;) {
    int two = r + 1 < BAND && !((y0 + r) & 1);
    int ty = fdiv(y0 + r, 2), by = fdiv(ty, SHIP_BLOCK) - ship_view.by0;
    uint16_t *ra = gfx_band + r * SCREEN_W, *rb = two ? ra + SCREEN_W : ra;
    r += 1 + two;
    if ((unsigned)by >= SHIP_VROWS) continue;
    int bx = bx0, u = tx0 & (SHIP_BLOCK - 1), x = -odd;   /* x: the screen column of the texel's left pixel */
    while (x < SCREEN_W) {
      const uint8_t *b = (unsigned)bx < SHIP_VCOLS ? ship_view.blk[by][bx] : 0;
      int k = SHIP_BLOCK - u, q = x;
      x += 2 * k;
      if (b) {
        const uint8_t *src = b + (ty & (SHIP_BLOCK - 1)) * SHIP_BLOCK + u;
        if (k > (SCREEN_W - q + 1) / 2) k = (SCREEN_W - q + 1) / 2;
        if (q < 0) {
          unsigned i = *src++;
          if (i) ra[0] = rb[0] = pal[i];
          q += 2, k--;
        }
        if (words) {
          uint32_t *wa = (uint32_t *)(void *)(ra + q), *wb = (uint32_t *)(void *)(rb + q);
          for (int j = 0; j < k; j++) {
            unsigned i = src[j];
            if (i) wa[j] = wb[j] = pal32[i];
          }
        } else {
          for (int j = 0; j < k; j++, q += 2) {
            unsigned i = src[j];
            if (!i) continue;
            uint16_t c = pal[i];
            ra[q] = rb[q] = c;
            if (q + 1 < SCREEN_W) ra[q + 1] = rb[q + 1] = c;
          }
        }
      }
      u = 0, bx++;
    }
  }
#else
  /* the texel column at the screen's left, and how many of its pixels show */
  int tx0 = fdiv(view.cx, SHIP_S), first = SHIP_S - (view.cx - tx0 * SHIP_S);
  int bx0 = fdiv(tx0, SHIP_BLOCK) - ship_view.bx0;
  for (int r = 0; r < BAND; r++) {
    int ty = fdiv(y0 + r, SHIP_S), by = fdiv(ty, SHIP_BLOCK) - ship_view.by0;
    if ((unsigned)by >= SHIP_VROWS) continue;
    uint16_t *row = gfx_band + r * SCREEN_W;
    int bx = bx0, u = tx0 & (SHIP_BLOCK - 1), x = 0, n = first;
    while (x < SCREEN_W) {
      const uint8_t *b = (unsigned)bx < SHIP_VCOLS ? ship_view.blk[by][bx] : 0;
      int k = SHIP_BLOCK - u;   /* texels of this block on the row */
      if (!b) {
        x += n + (k - 1) * SHIP_S;
      } else {
        const uint8_t *src = b + (ty & (SHIP_BLOCK - 1)) * SHIP_BLOCK + u;
        for (; k > 0 && x < SCREEN_W; k--, x += n, n = SHIP_S) {
          unsigned i = *src++;
          if (!i) continue;
          uint16_t c = pal[i];
          int e = x + n < SCREEN_W ? x + n : SCREEN_W;
          for (int q = x; q < e; q++) row[q] = c;
        }
      }
      n = SHIP_S, u = 0, bx++;
    }
  }
#endif
}

/* the ship's colour at screen pixel (x, y), or -1 for space */
static inline int ship_px(int x, int y) {
  unsigned i = ship_texel(fdiv(x + view.cx, SHIP_S), fdiv(y + view.cy, SHIP_S));
  return i ? ship_head()->pal[i] : -1;
}

/* an object in front, drawn again inside the rectangle: the floor's own pixels where it covers it */
static void restamp(const FrontRec *F, int cx0, int cy0, int cx1, int cy1) {
  const uint8_t *m = core(CORE_FRONT_MASKS + F->off);
  int stride = (F->w + 7) >> 3;
  int x0 = F->x * MASK_S - view.cx, y0 = F->y * MASK_S - view.cy;
  if (cy0 < gfx_y0) cy0 = gfx_y0;
  if (cy1 > gfx_y0 + BAND) cy1 = gfx_y0 + BAND;
  if (cy0 < y0) cy0 = y0;
  if (cy1 > y0 + F->h * MASK_S) cy1 = y0 + F->h * MASK_S;
  if (cx0 < x0) cx0 = x0;
  if (cx1 > x0 + F->w * MASK_S) cx1 = x0 + F->w * MASK_S;
  if (cx0 < 0) cx0 = 0;
  if (cx1 > SCREEN_W) cx1 = SCREEN_W;
  for (int y = cy0; y < cy1; y++) {
    const uint8_t *mr = m + (y - y0) / MASK_S * stride;
    uint16_t *row = gfx_band + (y - gfx_y0) * SCREEN_W;
    for (int x = cx0; x < cx1; x++) {
      int u = (x - x0) / MASK_S;
      if (!(mr[u >> 3] >> (u & 7) & 1)) continue;
      int c = ship_px(x, y);
      if (c >= 0) row[x] = (uint16_t)c;
    }
  }
}

/* ---- the things in depth order ---- */

enum { D_PLAYER, D_BODY, D_DOOR, D_FRONT };
typedef struct {
  float z;
  uint8_t kind, i;
  int16_t x, y;          /* screen position of its pivot */
  int16_t x0, y0, x1, y1; /* its rectangle */
  const Pic *pic;
  const uint16_t *pal;
  uint8_t flip, alpha;
} Item;
#define MAX_ITEMS (MAXP * 2 + 20)
static Item items[MAX_ITEMS];
static int nitems;
/* front objects near the screen */
static uint8_t fronts[N_FRONT];
static int nfronts;

static void add(int kind, int i, float z, int x, int y, const Pic *p, const uint16_t *pal, bool flip, int alpha) {
  if (!p || nitems >= MAX_ITEMS) return;
  Item *it = &items[nitems];
  int x0 = x - (flip ? p->w - p->ox : p->ox), y0 = y - p->oy;
  if (x0 >= SCREEN_W || y0 >= SCREEN_H || x0 + p->w <= 0 || y0 + p->h <= 0) return;
  *it = (Item){z, (uint8_t)kind, (uint8_t)i, (int16_t)x, (int16_t)y, (int16_t)x0, (int16_t)y0, (int16_t)(x0 + p->w),
               (int16_t)(y0 + p->h), p, pal, flip, (uint8_t)(alpha > 255 ? 255 : alpha)};
  nitems++;
}

const Pic *player_frame(const Player *P, float t) {
  if (!P->alive) return pic(PIC_GHOST + ((int)(t * 12) % N_GHOST));
  if (P->vent_anim == 1) {
    int f = (int)(P->anim_t * 24);
    return f < 7 ? pic(PIC_JUMP + f) : NULL;
  }
  if (P->vent_anim == 2) {
    int f = (int)(P->anim_t * 24) - 1;
    if (f < 0) return NULL;
    return pic(PIC_JUMP + (f < 7 ? 6 - f : 0));
  }
  if (P->walking) return pic(PIC_WALK + ((int)(P->anim_t * 24) % 12));
  return pic(PIC_IDLE);
}

bool player_visible(int j) {
  const Player *M = &g.p[g.me], *Q = &g.p[j];
  if (j == g.me) return Q->vent == NONE || Q->vent_anim;
  if (Q->vent != NONE && !Q->vent_anim) return false;
  if (!M->alive) return true;
  return Q->alive && sees_point(g.me, Q->pos, FEET_Y);
}

static bool body_visible(const Body *B) { return !g.p[g.me].alive || sees_point(g.me, B->pos, 0); }

void view_prepare(void) {
  const Player *M = &g.p[g.me];
  view.cx = (int)floorf(g.cam.x * PX_PER_UNIT + SHIP_OX) - SCREEN_W / 2;
  view.cy = (int)floorf(-g.cam.y * PX_PER_UNIT + SHIP_OY) - SCREEN_H / 2;
  view.cams = g.screen == S_PLAY && mg_cams_open();
  /* (the cameras' panel: their views over the ship's cache, nothing behind) */
  if (!view.cams) ship_prepare(view.cx, view.cy);
  view.radius = vision_radius(g.me);
  view.dark = M->alive;
  if (view.dark) {
    V2 c = {M->pos.x, M->pos.y + FEET_Y};
    float pts[2 * VIEW_MAXPTS];
    view.npts = ship_vision(c, view.radius, pts, VIEW_MAXPTS);
    for (int k = 0; k < view.npts; k++) {
      view.pts[2 * k] = pts[2 * k] * PX_PER_UNIT + SHIP_OX - view.cx;
      view.pts[2 * k + 1] = -pts[2 * k + 1] * PX_PER_UNIT + SHIP_OY - view.cy;
    }
  }
  nusable = 0, main_cons = -1;
  if (g.screen == S_PLAY && g.overlay == O_NONE && M->vent == NONE) {
    int what = -1, act = hud_action(&what);
    for (int c = 0; c < N_CONSOLES && nusable < 8; c++)
      if (console_use(g.me, c) >= 0) usable[nusable++] = (uint8_t)c;
    if (act == 1 || act >= 4) main_cons = what;
  }
  nitems = 0;
  view.target = -1;
  if (M->imp && M->alive && M->kill_cd <= 0 && g.screen == S_PLAY) view.target = kill_target(g.me);
  /* doors */
  for (int d = 0; d < N_DOORS; d++) {
    const DoorRec *D = &DOORS[d];
    float a = g.door_anim[d];
    int f;
    if (g.door_t[d] > 0) f = (int)(a * 24) < DOOR_CLOSE_FRAMES ? (int)(a * 24) : DOOR_CLOSE_FRAMES - 1;
    else f = (int)(a * 24) < DOOR_OPEN_FRAMES ? DOOR_CLOSE_FRAMES + (int)(a * 24) : 0;
    add(D_DOOR, d, D->y / 1000.0f, sx_of(D->x), sy_of(D->y), pic((D->front ? PIC_DOOR_FRONT : PIC_DOOR_SIDE) + f), NULL,
        false, 256);
  }
  /* bodies */
  for (int b = 0; b < MAXP; b++) {
    const Body *B = &g.bodies[b];
    if (!B->on || !body_visible(B)) continue;
    add(D_BODY, b, B->pos.y / 1000.0f, sx_of(B->pos.x + 0.04f), sy_of(B->pos.y - 0.016f), pic(PIC_DEAD),
        color_pal[g.p[B->who].color], false, 256);
  }
  /* players: the dead only for the dead, see-through */
  for (int j = 0; j < g.nplayers; j++) {
    const Player *Q = &g.p[j];
    if (!player_visible(j)) continue;
    const Pic *p = player_frame(Q, g.t + j * 0.37f);
    add(D_PLAYER, j, Q->pos.y / 1000.0f, sx_of(Q->pos.x), sy_of(Q->pos.y + FEET_Y), p, color_pal[Q->color], Q->flip,
        Q->alive ? 256 : 160);
  }
  /* back to front (the larger z farther) */
  for (int a = 1; a < nitems; a++) {
    Item v = items[a];
    int b = a - 1;
    while (b >= 0 && items[b].z < v.z) items[b + 1] = items[b], b--;
    items[b + 1] = v;
  }
  nfronts = 0;
  for (int f = 0; f < N_FRONT; f++) {
    int x = FRONT[f].x * MASK_S - view.cx, y = FRONT[f].y * MASK_S - view.cy;
    if (x < SCREEN_W && y < SCREEN_H && x + FRONT[f].w * MASK_S > 0 && y + FRONT[f].h * MASK_S > 0)
      fronts[nfronts++] = (uint8_t)f;
  }
}

static void draw_items(void) {
  for (int k = 0; k < nitems; k++) {
    const Item *it = &items[k];
    if (!gfx_rows(it->y0 - 1, it->y1 + 1)) continue;
    if (it->kind == D_PLAYER && it->i == view.target) {
      /* the impostor's target outlined in red (PlayerControl.SetOutline) */
      for (int d = 0; d < 4; d++)
        gfx_spr_tint_flip(it->pic, it->x + (d == 0) - (d == 1), it->y + (d == 2) - (d == 3), it->flip, 0xF800, 256);
    }
    gfx_spr(it->pic, it->x, it->y, it->flip, it->pal, it->alpha);
    if (it->kind == D_DOOR) continue;
    /* what stands in front of it, drawn again over it */
    for (int n = 0; n < nfronts; n++) {
      const FrontRec *F = &FRONT[fronts[n]];
      if (F->z >= it->z) continue;
      int x = F->x * MASK_S - view.cx, y = F->y * MASK_S - view.cy;
      if (x >= it->x1 || y >= it->y1 || x + F->w * MASK_S <= it->x0 || y + F->h * MASK_S <= it->y0) continue;
      restamp(F, it->x0, it->y0, it->x1, it->y1);
    }
    /* doors in front of it */
    for (int n = k + 1; n < nitems; n++) {
      const Item *d = &items[n];
      if (d->kind != D_DOOR || d->x0 >= it->x1 || d->y0 >= it->y1 || d->x1 <= it->x0 || d->y1 <= it->y0) continue;
      gfx_spr_clip(d->pic, d->x, d->y, false, NULL, 256, it->x0, it->y0, it->x1, it->y1);
    }
  }
}

/* the vents' lids while someone jumps in or out (enterVent: 18 frames at 24 a second) */
static void draw_vents(void) {
  for (int v = 0; v < N_VENTS; v++) {
    float a = g.t - g.vent_t[v];
    if (a < 0 || a >= N_VENT_FRAMES / 24.0f) continue;
    int f = (int)(a * 24);
    gfx_spr(pic(PIC_VENT + f), sx_of(VENTS[v].x), sy_of(VENTS[v].y), false, NULL, 256);
  }
}

/* the usable consoles' yellow outline (Console.SetOutline), the one OK would use lit up */
static void draw_outlines(void) {
  const uint8_t *masks = core(CORE_CONS_MASKS);
  for (int k = 0; k < nusable; k++) {
    const ConsPic *C = &CONS_PIC[usable[k]];
    const uint8_t *m = masks + C->off;
    /* (its mask in texels, the outline in screen pixels) */
    int stride = (C->w + 7) >> 3, x0 = C->x * SHIP_S - view.cx, y0 = C->y * SHIP_S - view.cy;
    int w = C->w * SHIP_S, h = C->h * SHIP_S;
    bool lit = usable[k] == main_cons;
#define IN(u, v)                                                                                                       \
  ((unsigned)(u) < (unsigned)w && (unsigned)(v) < (unsigned)h &&                                                       \
   (m[(v) / SHIP_S * stride + ((u) / SHIP_S >> 3)] >> ((u) / SHIP_S & 7) & 1))
    for (int y = y0 - 1; y <= y0 + h; y++) {
      if (y < gfx_y0 || y >= gfx_y0 + BAND) continue;
      uint16_t *row = gfx_band + (y - gfx_y0) * SCREEN_W;
      int v = y - y0;
      for (int x = x0 - 1; x <= x0 + w; x++) {
        if ((unsigned)x >= SCREEN_W) continue;
        int u = x - x0;
        if (IN(u, v)) {
          if (lit) row[x] = blend(row[x], 0xFFE0, 60);
        } else if (IN(u - 1, v) || IN(u + 1, v) || IN(u, v - 1) || IN(u, v + 1))
          row[x] = 0xFFE0;
      }
    }
#undef IN
  }
}

/* outside the light: the ship darker (and nobody there) */
static void draw_dark(void) {
  if (!view.dark) return;
  /* the polygon's edges that reach this band */
  static float e[4 * 256];
  int ne = 0;
  float b0 = (float)gfx_y0, b1 = (float)(gfx_y0 + BAND);
  for (int i = 0, j = view.npts - 1; i < view.npts; j = i++) {
    float yi = view.pts[2 * i + 1], yj = view.pts[2 * j + 1];
    if ((yi < b0 && yj < b0) || (yi > b1 && yj > b1) || yi == yj || ne >= 256) continue;
    e[4 * ne] = view.pts[2 * j], e[4 * ne + 1] = yj, e[4 * ne + 2] = view.pts[2 * i], e[4 * ne + 3] = yi;
    ne++;
  }
  for (int r = 0; r < BAND; r++) {
    float yc = gfx_y0 + r + 0.5f, xs[48];
    int k = 0;
    for (int n = 0; n < ne && k < 48; n++) {
      const float *q = e + 4 * n;
      if ((q[1] > yc) != (q[3] > yc)) xs[k++] = q[0] + (yc - q[1]) * (q[2] - q[0]) / (q[3] - q[1]);
    }
    for (int a = 1; a < k; a++) {
      float v = xs[a];
      int b = a - 1;
      while (b >= 0 && xs[b] > v) xs[b + 1] = xs[b], b--;
      xs[b + 1] = v;
    }
    uint16_t *row = gfx_band + r * SCREEN_W;
    int x = 0;
    for (int s = 0; s + 1 < k; s += 2) {
      int xa = (int)ceilf(xs[s] - 0.5f), xb = (int)ceilf(xs[s + 1] - 0.5f);
      if (xa > SCREEN_W) xa = SCREEN_W;
      if (xb > SCREEN_W) xb = SCREEN_W;
      for (; x < xa; x++) row[x] = (uint16_t)(((row[x] >> 2) & 0x39E7) + ((row[x] >> 3) & 0x18E3));
      if (xb > x) x = xb;
    }
    for (; x < SCREEN_W; x++) row[x] = (uint16_t)(((row[x] >> 2) & 0x39E7) + ((row[x] >> 3) & 0x18E3));
  }
}

static void draw_names(void) {
  const Player *M = &g.p[g.me];
  for (int k = 0; k < nitems; k++) {
    const Item *it = &items[k];
    if (it->kind != D_PLAYER) continue;
    const Player *Q = &g.p[it->i];
    uint16_t c = (M->imp && Q->imp) ? rgb565(0xFF1919) : 0xFFFF;
    gfx_text(FONT_SMALL, it->x, it->y - 19, COLOR_NAMES[Q->color], c, 0, 1, 1);
  }
}

void view_draw(void) {
  if (view.cams) {
    gfx_fill(0, gfx_y0, SCREEN_W, BAND, 0, 256);
    return;
  }
  draw_tiles();
  draw_vents();
  draw_outlines();
  draw_items();
  draw_dark();
  draw_names();
}

/* the ship seen through a camera k (scale px a unit, centred on c, in the rectangle): its floor made once when the
 * cameras open (the ship's blocks it shows unpacked one at a time), the players over it */
void view_camera(int k, V2 c, float scale, int rx, int ry, int rw, int rh) {
  bool ready;
  uint8_t *views = ship_cams(&ready);
  if (!ready) {
    for (int v = 0; v < 4; v++) {
      const CamRec *C = &CAMS[v];
      float sc = (float)CAMS_H / (2 * C->size), kk = PX_PER_UNIT / sc;
      float sx0 = C->x * PX_PER_UNIT + SHIP_OX - (CAMS_W / 2) * kk, sy0 = -C->y * PX_PER_UNIT + SHIP_OY - (CAMS_H / 2) * kk;
      uint8_t *out = views + v * CAMS_SW * CAMS_H;
      memset(out, 0, CAMS_SW * CAMS_H);
      int bx0 = fdiv(fdiv((int)sx0, SHIP_S), SHIP_BLOCK), by0 = fdiv(fdiv((int)sy0, SHIP_S), SHIP_BLOCK);
      int bx1 = fdiv(fdiv((int)(sx0 + CAMS_W * kk), SHIP_S), SHIP_BLOCK);
      int by1 = fdiv(fdiv((int)(sy0 + CAMS_H * kk), SHIP_S), SHIP_BLOCK);
      for (int by = by0; by <= by1; by++)
        for (int bx = bx0; bx <= bx1; bx++) {
          const uint8_t *b = ship_block_tmp(bx, by);
          if (!b) continue;
          for (int y = 0; y < CAMS_H; y++) {
            int ty = fdiv((int)(sy0 + y * kk), SHIP_S);
            if (fdiv(ty, SHIP_BLOCK) != by) continue;
            for (int x = 0; x < CAMS_SW; x++) {
              int tx = fdiv((int)(sx0 + (2 * x + 0.5f) * kk), SHIP_S);
              if (fdiv(tx, SHIP_BLOCK) == bx)
                out[y * CAMS_SW + x] = b[(ty & (SHIP_BLOCK - 1)) * SHIP_BLOCK + (tx & (SHIP_BLOCK - 1))];
            }
          }
        }
    }
  }
  const uint16_t *pal = ship_head()->pal;
  const uint8_t *view_k = views + k * CAMS_SW * CAMS_H;
  int y0 = ry > gfx_y0 ? ry : gfx_y0, y1 = ry + rh < gfx_y0 + BAND ? ry + rh : gfx_y0 + BAND;
  for (int y = y0; y < y1; y++) {
    uint16_t *row = gfx_band + (y - gfx_y0) * SCREEN_W;
    const uint8_t *src = view_k + (y - ry) * CAMS_SW;
    for (int x = 0; x < rw && x < CAMS_W; x++) row[rx + x] = src[x >> 1] ? pal[src[x >> 1]] : 0;
  }
  /* who is there */
  for (int j = 0; j < g.nplayers; j++) {
    const Player *Q = &g.p[j];
    if (!Q->alive || (Q->vent != NONE && !Q->vent_anim)) continue;
    float px = rx + rw / 2 + (Q->pos.x - c.x) * scale, py = ry + rh / 2 - (Q->pos.y + FEET_Y - c.y) * scale;
    if (px < rx - 20 || px > rx + rw + 20 || py < ry - 20 || py > ry + rh + 20) continue;
    const Pic *p = player_frame(Q, g.t);
    if (!p) continue;
    float s = scale / PX_PER_UNIT;
    gfx_pic(p, px, py, Q->flip ? -s : s, s, 0, color_pal[Q->color], 256);
  }
  for (int b = 0; b < MAXP; b++) {
    const Body *B = &g.bodies[b];
    if (!B->on) continue;
    float px = rx + rw / 2 + (B->pos.x - c.x) * scale, py = ry + rh / 2 - (B->pos.y - c.y) * scale;
    if (px < rx - 20 || px > rx + rw + 20 || py < ry - 20 || py > ry + rh + 20) continue;
    float s = scale / PX_PER_UNIT;
    gfx_pic(pic(PIC_DEAD), px, py, s, s, 0, color_pal[g.p[B->who].color], 256);
  }
}

/* Among Us: every picture, font and block of the ship in data.bin (tools/shrink.py) decoded and checked against what
 * the drawing expects (play --assets), and the cameras' views and the ship's cache walked all over the ship. */
#include <stdio.h>
#include <string.h>
#include "../src/game.h"
#include "../src/gfx.h"
#include "../src/res.h"
#include "../src/view.h"
#include "../src/world.h"

static int checks, failed;
static void check(bool ok, const char *what, int id) {
  checks++;
  if (!ok) {
    failed++;
    printf("FAIL %s (%d)\n", what, id);
  }
}

/* a picture: its size a whole number of stored pixels, its pixels within its colours */
static void check_pic(const Pic *p, int id) {
  check(p->w > 0 && p->h > 0 && p->w <= 2 * SCREEN_W && p->h <= 2 * SCREEN_H, "picture size", id);
  check(p->scale >= 1 && p->scale <= 4 && p->w % p->scale == 0 && p->h % p->scale == 0, "picture scale", id);
  int n = p->flags & P_MIX ? N_MIX : pic_ncolors(p), bpp = pic_bpp(p);
  check(n <= 1 << bpp || bpp == 8, "colours for the bits", id);
  const uint8_t *px = pic_px(p);
  unsigned top = 0;
  for (int y = 0; y < p->h; y += p->scale)
    for (int x = 0; x < p->w; x += p->scale) {
      unsigned i = pic_index(p, px, x, y);
      if (i > top) top = i;
    }
  check((int)top < n, "pixels within the colours", id);
}

int assets(void) {
  /* every picture drawn: its bank unpacked as needed */
  int npic = 0;
  for (int id = 0; id < N_PICS; id++) {
    const Pic *p = pic(id);
    if (!p) continue;
    npic++;
    check_pic(p, id);
  }
  check(npic > 200, "pictures there", npic);
  /* the kill's frames in their slots */
  for (int k = 0; k < N_KILL_IMP; k++) {
    const Pic *a = pic_in(PIC_KILL_IMP + k, 1), *b = pic_in(PIC_KILL_VICTIM + k, 2);
    check(a && b, "kill frames", k);
    if (a && b) check_pic(a, PIC_KILL_IMP + k), check_pic(b, PIC_KILL_VICTIM + k);
  }
  /* the pictures the code draws by name */
  static const int NEED[] = {PIC_IDLE, PIC_DEAD, PIC_VOTE_ICON, PIC_PLATE_PLAYER, PIC_IDLE_BIG, PIC_DEADBODY_BIG,
                             PIC_UI_MAP, PIC_UI_USEBUTTON, PIC_UI_KILLBUTTON, PIC_UI_REPORTED, PIC_UI_REPORTED_FLAMES,
                             PIC_MEETING, PIC_KILLBG, PIC_BG_CARD, PIC_BG_EMERGENCY, PIC_UI_BANNERLOGO_AMONGUS,
                             PIC_UI_NO_SHH, PIC_DOOR_SIDE, PIC_DOOR_FRONT, PIC_VENT};
  for (unsigned k = 0; k < sizeof NEED / sizeof NEED[0]; k++) check(pic(NEED[k]) != 0, "a picture drawn", NEED[k]);
  for (int k = 0; k < 12; k++) check(pic(PIC_WALK + k) != 0, "walk frames", k);
  for (int k = 0; k < N_GHOST; k++) check(pic(PIC_GHOST + k) != 0, "ghost frames", k);
  for (int k = 0; k < 7; k++) check(pic(PIC_JUMP + k) != 0, "vent jump frames", k);
  for (int k = 0; k < N_VENT_FRAMES; k++) check(pic(PIC_VENT + k) != 0, "vent frames", k);
  for (int k = 0; k < DOOR_CLOSE_FRAMES + DOOR_OPEN_FRAMES; k++)
    check(pic(PIC_DOOR_SIDE + k) && pic(PIC_DOOR_FRONT + k), "door frames", k);
  /* the fonts: every glyph's bits inside the core */
  for (int f = FONT_SMALL; f <= FONT_HUGE; f++) {
    const Font *F = font(f);
    check(F->first == 32 && F->count == 95 && F->height > 8, "a font", f);
    for (int k = 0; k < F->count; k++) {
      const Glyph *G = &font_glyphs(F)[k];
      const uint8_t *end = font_bits(F) + G->off + (G->w * G->h + 3) / 4;
      check(end <= core(0) + CORE_SIZE, "glyph bits", k);
    }
    check(gfx_text_width(f, "Among Us") > 20, "text width", f);
  }
  check(gfx_text_width(FONT_HUGE, "Paused") == 2 * gfx_text_width(FONT_BIG, "Paused"), "the huge font", 0);
  /* the masks inside the core */
  for (int k = 0; k < N_FRONT; k++)
    check(CORE_FRONT_MASKS + FRONT[k].off + (FRONT[k].w + 7) / 8 * FRONT[k].h <= CORE_SIZE, "front mask", k);
  for (int k = 0; k < N_CONSOLES; k++)
    check(CORE_CONS_MASKS + CONS_PIC[k].off + (CONS_PIC[k].w + 7) / 8 * CONS_PIC[k].h <= CORE_SIZE, "console mask", k);
  /* the ship: every block unpacked, its colours within the palette; the cache walked over the whole ship */
  const ShipHead *H = ship_head();
  check(H->tw <= H->bw * SHIP_BLOCK && H->th <= H->bh * SHIP_BLOCK, "ship size", 0);
  int blocks = 0;
  for (int by = 0; by < H->bh; by++)
    for (int bx = 0; bx < H->bw; bx++) {
      const uint8_t *b = ship_block_tmp(bx, by);
      if (!b) continue;
      blocks++;
      unsigned top = 0;
      for (int i = 0; i < SHIP_BLOCK * SHIP_BLOCK; i++)
        if (b[i] > top) top = b[i];
      check(top < SHIP_COLORS, "ship block colours", by * H->bw + bx);
    }
  check(blocks > 50, "ship blocks", blocks);
  int same = 0, tried = 0;
  for (int cy = -300; cy < H->th * SHIP_S + 300; cy += 37)
    for (int cx = -400; cx < H->tw * SHIP_S + 400; cx += 53) {
      ship_prepare(cx, cy);
      unsigned got[40];
      for (int k = 0; k < 40; k++) {
        int x = (k * 97) % SCREEN_W, y = (k * 61) % SCREEN_H;
        got[k] = ship_texel(fdiv(cx + x, SHIP_S), fdiv(cy + y, SHIP_S));
      }
      for (int k = 0; k < 40; k++) {
        int x = (k * 97) % SCREEN_W, y = (k * 61) % SCREEN_H;
        int tx = fdiv(cx + x, SHIP_S), ty = fdiv(cy + y, SHIP_S);
        unsigned a = got[k];
        /* (the same texel, unpacked on its own) */
        const uint8_t *b = ship_block_tmp(fdiv(tx, SHIP_BLOCK), fdiv(ty, SHIP_BLOCK));
        unsigned c = b ? b[(ty & (SHIP_BLOCK - 1)) * SHIP_BLOCK + (tx & (SHIP_BLOCK - 1))] : 0;
        tried++, same += a == c;
      }
    }
  check(same == tried, "the ship's cache gives the ship's texels", tried - same);
  /* the saves' RAM: what was there unpacked again */
  uint32_t room;
  uint8_t *r = scratch_borrow(&room);
  memset(r, 0xAA, room);
  check(room >= 22528, "room for the saves", (int)room);
  const Pic *p = pic(PIC_BG_CARD);
  check(p && p->w > 100, "a bank after the saves", 0);
  ship_prepare(1000, 300);
  ship_prepare(1000, 300);
  check(ship_texel(fdiv(1160, SHIP_S), fdiv(420, SHIP_S)) < SHIP_COLORS, "the ship after the saves", 0);
  printf("ASSETS %d checks, %d failed (%d pictures, %d ship blocks)\n", checks, failed, npic, blocks);
  return failed;
}

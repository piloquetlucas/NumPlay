/* NumPlay's NumBlocks made small and fast: its tables as tools/shrink.py leaves them (textures, icons, colours,
 * boxes, recipes), the regions rays skip, the light kept as the cache moves, menus drawn only when they change,
 * the options record as older versions saved it, and a run of random keys that must not crash. */
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/nb.h"

extern uint32_t host_keys, host_time, perf_frames;
extern uint64_t host_raw;
extern uint16_t host_fb[SCREEN_W * SCREEN_H];
void game_init(void);
bool game_frame(void);
void host_save_dir(const char *d);
bool plat_save(const char *name, const void *data, uint32_t len);
extern bool start_in_world;
extern int64_t start_seed;

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* how many of an icon's 16 x 16 texels show (-1: no icon) */
static int icon_shown(int ic) {
  if (ic < 0) return -1;
  int n = 0;
  for (int v = 0; v < 16; v++)
    for (int u = 0; u < 16; u++) {
      if (ic & (ICON_CUBE | ICON_FLAT)) n += icon_texel(ic, u, v) >= 0;
      else {
        int k = SPR_HALF(ic) ? 1 : 0, w = spr_w[ic];
        if ((u >> k) >= w || (v >> k) >= spr_h[ic]) continue;
        const uint8_t *s = spr_px + spr_off[ic] + (v >> k) * ((w + 1) / 2);
        int x = u >> k;
        n += ((x & 1) ? s[x >> 1] >> 4 : s[x >> 1] & 15) != 0;
      }
    }
  return n;
}

static void tables(void) {
  /* textures: 8 x 8 but for the HD ones (16 x 16: the ground, stone, trees...), each texel's colour in its palette
   * (16), the palette's colours in gpal; in the pool one after the other */
  int bad = 0, hd = 0, at = 0;
  for (int t = 0; t < NTEX; t++) {
    bool full = tex_off[t] & TEX_HD, fine = false;
    hd += full;
    bad += (tex_off[t] & 0x7FFF) != at;
    at += full ? 128 : 32;
    for (int v = 0; v < 16; v++)
      for (int u = 0; u < 16; u++) {
        int i = tex_at(t, u, v);
        bad += i < 0 || i > 15;
        if (!full) bad += tex_at(t, u, v) != tex_at(t, u | 1, v | 1);   /* (2 x 2 of 16 a texel) */
        else fine |= tex_at(t, u, v) != tex_at(t, u | 1, v | 1);
      }
    bad += full && !fine;
  }
  CHECK(bad == 0 && hd >= 40 && (tex_off[TX_GRASS_TOP] & TEX_HD) && (tex_off[TX_STONE] & TEX_HD));
  /* every block's and item's icon shows something, and the icons kept as sprites are 8 x 8, at twice that */
  int blocks = 0, cubes = 0, flats = 0, items = 0;
  for (int b = 1; b < B_N; b++) {
    int ic = item_icon(b);
    if (ic < 0) continue;
    blocks++;
    cubes += (ic & ICON_CUBE) != 0, flats += (ic & ICON_FLAT) != 0;
    if (!(ic & (ICON_CUBE | ICON_FLAT))) CHECK(spr_w[ic] == 8 && spr_h[ic] == 8 && SPR_HALF(ic));
    int n = icon_shown(ic);
    if (n < 1) printf("FAIL block %d (%s): its icon shows %d texels\n", b, item_label(b), n), fails++;   /* (a wheat seedling: one) */
  }
  for (int id = 256; id < 256 + N_ITEMS; id++) {
    int ic = item_icon(id);
    if (ic < 0) continue;
    items++;
    CHECK(spr_w[ic] == 8 && spr_h[ic] == 8 && SPR_HALF(ic));
    int n = icon_shown(ic);
    if (n < 8) printf("FAIL item %d (%s): its icon shows %d texels\n", id, item_label(id), n), fails++;
  }
  /* a whole block's icon: its top lit fully, its sides darker (stone: one colour across) */
  int top = icon_texel(ICON_CUBE | B_COBBLESTONE, 8, 2), left = icon_texel(ICON_CUBE | B_COBBLESTONE, 3, 10);
  int right = icon_texel(ICON_CUBE | B_COBBLESTONE, 12, 10);
  CHECK(top >= 0 && left >= 0 && right >= 0 && icon_texel(ICON_CUBE | B_COBBLESTONE, 0, 0) < 0);
  CHECK(icon_texel(ICON_CUBE | B_COBBLESTONE, 15, 15) < 0 && icon_texel(ICON_CUBE | B_COBBLESTONE, 8, 15) >= 0);
  /* the screens' big pictures at half size: a button is 200 x 20 on screen */
  CHECK(SPR_HALF(SP_BUTTON) && spr_w[SP_BUTTON] == 100 && spr_h[SP_BUTTON] == 10 && SPR_HALF(SP_STEVE));
  CHECK(!SPR_HALF(SP_HOTBAR) && spr_w[SP_HOTBAR] == 182 && !SPR_HALF(SP_HEART));
  /* the boxes: a slab is half a block, a cube none */
  CHECK(blk_nbox[B_STONE] == 0 && blk_box_of(B_STONE_SLAB)[0][4] == 8 && blk_box_of(B_STONE_SLAB)[0][3] == 16);
  /* recipes: a pickaxe of planks, its ingredients from the pool */
  int pick = -1;
  for (int r = 0; r < N_RECIPES; r++)
    if (recipes[r].out == I_WOODEN_PICKAXE) pick = r;
  CHECK(pick >= 0 && recipes[pick].w == 3 && recipes[pick].h == 3 && RC_IN(&recipes[pick], 4) == I_STICK);
  printf("  textures: %d, %d of them 16 x 16, the others 8 x 8; icons: %d blocks' (%d whole blocks, %d plants made from "
         "textures), %d items'\n", NTEX, hd, blocks, cubes, flats, items);
}

/* the regions (nb.h): empty, what kind, how high what is in each goes */
static int regions_wrong(void) {
  int wrong = 0;
  for (int my = 0; my < MCY; my++)
    for (int mz = 0; mz < MCZ; mz++)
      for (int mx = 0; mx < MCX; mx++) {
        int top = 0, water = 1;
        for (int y = 0; y < 4; y++)
          for (int z = 0; z < 4; z++)
            for (int x = 0; x < 4; x++) {
              int b = VB(VC_I(mx * 4 + x, my * 4 + y, mz * 4 + z));
              if (b != B_AIR) top = y + 1, water &= is_water(b);
            }
        int want = top ? (water ? 2 : 1) | top << 2 : 0;
        wrong += vmac[(my * MCZ + mz) * MCX + mx] != want;
      }
  return wrong;
}

static uint8_t old_vc[VCY * VCZ * VCX], old_vl[VCY * VCZ * VCX];

int main(void) {
  host_save_dir("build/unit-saves");
  tables();

  /* the options as an older version saved them (without the render distance): Short, the rest as saved */
  {
    Options o = opt;
    o.difficulty = 3, o.look = 150;
    plat_save("numblocks.cfg", &o, offsetof(Options, view));   /* (save.c's OPTIONS_REC) */
    opt.view = 1;
    load_options();
    CHECK(opt.difficulty == 3 && opt.look == 150 && opt.view == 1 && view_far() == 16);
    opt.view = 0;
    save_options();
    opt.view = 2;
    load_options();
    CHECK(opt.view == 0 && view_far() == 12);
    opt.view = 1, opt.difficulty = 2, opt.look = 100;
    save_options();
  }

  /* into a world (seed 42): the regions as the cache is made */
  start_in_world = true, start_seed = 42;
  game_init();
  for (int k = 0; k < 40; k++) host_time += 33, game_frame();
  CHECK(regions_wrong() == 0);
  /* walking far east (the cache moves, its light kept and lit again only where it is new) ... */
  host_keys = 0;
  float x0 = pl.x;
  pl.mode = 1, pl.flying = true;   /* (Creative, flying: nothing in the way) */
  pl.yaw = -90;                    /* (east) */
  for (int k = 0; k < 600 && pl.x < x0 + 70; k++) {
    host_keys = K_FWD | K_SPRINT;
    host_time += 33, game_frame();
  }
  host_keys = 0;
  for (int k = 0; k < 60; k++) host_time += 33, game_frame();
  CHECK(pl.x > x0 + 60 && !world_pending());
  CHECK(regions_wrong() == 0);
  /* ... is as the same place made at once, all of it lit */
  int ox = vc_x0, oy = vc_y0, oz = vc_z0;
  memcpy(old_vc, vc, sizeof vc), memcpy(old_vl, vl, sizeof vl);
  world_new(42, "nbt");
  world_follow(pl.x, pl.y, pl.z);
  while (world_pending()) world_follow(pl.x, pl.y, pl.z);
  int same_blocks = 0, both = 0, light_diff = 0, light_off = 0;
  for (int y = 0; y < VCY; y++)
    for (int z = 0; z < VCZ; z++)
      for (int x = 0; x < VCX; x++) {
        int wx = x + ox - vc_x0, wy = y + oy - vc_y0, wz = z + oz - vc_z0;
        if ((unsigned)wx >= VCX || (unsigned)wy >= VCY || (unsigned)wz >= VCZ) continue;
        int i = VC_I(x, y, z), j = VC_I(wx, wy, wz);
        both++;
        same_blocks += old_vc[i] == vc[j];
        light_diff += old_vl[i] != vl[j];
        int d = (old_vl[i] & 15) - (vl[j] & 15);
        light_off += d > 2 || d < -2;
      }
  printf("  walked %.0f blocks: %d cells to compare, %d blocks differ, light differs in %d (by more than 2: %d)\n",
         pl.x - x0, both, both - same_blocks, light_diff, light_off);
  CHECK(both > VCX * VCY * VCZ / 2 && same_blocks == both && light_diff * 50 < both && light_off * 200 < both);
  world_follow(pl.x, pl.y, pl.z);

  /* the game paused: drawn again only when a key changes, or every 300 ms */
  pl.mode = 0, pl.flying = false;
  gui_menu(GUI_PAUSE);
  host_time += 33, game_frame();
  uint32_t f0 = perf_frames;
  for (int k = 0; k < 30; k++) host_time += 33, game_frame();   /* (a second) */
  uint32_t idle = perf_frames - f0;
  CHECK(idle >= 2 && idle <= 4);
  host_keys = K_DOWN;
  host_time += 33, game_frame();
  CHECK(perf_frames == f0 + idle + 1);
  host_keys = 0;
  host_time += 33, game_frame();
  CHECK(perf_frames == f0 + idle + 2);
  printf("  paused: %u pictures in a second without keys\n", idle);
  host_keys = K_PAUSE;
  host_time += 33, game_frame();
  host_keys = 0;
  host_time += 33, game_frame();
  CHECK(gui == GUI_NONE);

  /* random keys (not Home) for a while, screens and all: no crash, nothing out of place */
  srand(7);
  for (int k = 0; k < 3000; k++) {
    uint32_t r = (uint32_t)rand() ^ (uint32_t)rand() << 16;
    host_keys = r & ~(uint32_t)K_HOME & (rand() % 4 ? 0xFFFFFFFFu : 0);
    host_raw = (uint64_t)(r & 0xFFFF) << 12;
    host_time += 20 + rand() % 60;
    if (!game_frame()) break;
    if (pl.dead && (k & 63) == 0) gui = GUI_NONE, pl.dead = false, pl.health = 20;
  }
  host_keys = 0, host_raw = 0;
  CHECK(regions_wrong() == 0);
  int black = 0;
  for (int i = 0; i < SCREEN_W * SCREEN_H; i++) black += host_fb[i] == 0;
  printf("  3000 frames of random keys: at %.0f %.0f %.0f, %s\n", pl.x, pl.y, pl.z,
         black == SCREEN_W * SCREEN_H ? "a black screen" : "a picture");
  CHECK(black < SCREEN_W * SCREEN_H);
  printf("%s\n", fails ? "FAILED" : "all good (NumPlay's NumBlocks, small and fast)");
  return fails != 0;
}

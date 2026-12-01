/* The home screen: a still grid of games, like the calculator's own home screen. Nothing moves and
 * nothing is drawn while no key is pressed: the screen is drawn once, then only the cells a key press
 * changes, and between presses the app waits for the next key in the calculator's event loop (which
 * sleeps the processor). Each game is its tiny icon (game_icons.c) drawn twice as big, or else a coloured tile with
 * its initials, its name under it. The last
 * cell opens the settings. */
#include "ui.h"
#include "game_icons.h"
#include <string.h>
#include "../../games/common/np_text.h"

#define COLS 4
#define HEADER_H 22
#define CELL_W (SCREEN_W / COLS)
#define CELL_H 72
#define ROWS_SHOWN ((SCREEN_H - HEADER_H) / CELL_H)
#define TILE 44

#define BG 0xF4F4F4
#define HEADER 0xFFB734
#define INK 0x202124
#define SELECT 0xFFB734
#define SETTINGS_TILE 0x6C7A96

typedef struct {
  int n;
  int8_t item[NP_MAX_GAMES + 1]; /* game index, or -1 for the settings cell */
  int sel, top;                  /* the selected cell, the first row shown */
} home_t;

static int luma(uint32_t c) { return (int)(((c >> 16) & 0xFF) * 3 + ((c >> 8) & 0xFF) * 6 + (c & 0xFF)) / 10; }
/* the game's top colour, or its accent or bottom one when that is too light for white initials */
static uint32_t tile_color(int game) {
  if (game < 0) return SETTINGS_TILE;
  const np_game_t *g = &np_games[game];
  if (luma(g->top) < 170) return g->top;
  if (luma(g->accent) < 170) return g->accent;
  return luma(g->bottom) < 170 ? g->bottom : gfx_lerp888(g->top, 0, 110);
}
static const char *item_title(int game) { return game < 0 ? T("Settings") : np_games[game].title; }

/* a game's initials: the first letters of its first two words, or its first two letters, or a number as it is */
static void initials(const char *s, char out[5]) {
  int n = 0;
  if (*s >= '0' && *s <= '9') {
    while (n < 4 && s[n] >= '0' && s[n] <= '9') out[n] = s[n], n++;
    out[n] = 0;
    return;
  }
  out[n++] = *s;
  for (const char *c = s + 1; *c && *c != ' '; c++) /* NumDash: ND */
    if (*c >= 'A' && *c <= 'Z') {
      out[n++] = *c;
      out[n] = 0;
      return;
    }
  const char *sp = s;
  while (*sp && *sp != ' ' && *sp != '-') sp++;
  if (*sp && sp[1]) out[n++] = sp[1];
  else if (s[1]) out[n++] = (char)(s[1] >= 'A' && s[1] <= 'Z' ? s[1] + 32 : s[1]);
  out[n] = 0;
}

static const np_game_icon_t *icon_of(int game) {
  if (game < 0) return NULL;
  for (const np_game_icon_t *i = np_game_icons; i->id; i++)
    if (!strcmp(i->id, np_games[game].id)) return i;
  return NULL;
}

bool np_draw_game_icon(int game, int x, int y, int size, int radius, int dim) {
  const np_game_icon_t *icon = icon_of(game);
  if (!icon) return false;
  uint8_t px[NP_ICON * NP_ICON];
  for (int j = 0; j < NP_ICON * NP_ICON; j++) px[j] = (uint8_t)(j & 1 ? icon->px[j >> 1] & 15 : icon->px[j >> 1] >> 4);
  gfx_image(px, icon->pal, 16, NP_ICON, NP_ICON, x, y, size, size, radius, dim);
  return true;
}

static void cell_box(const home_t *h, int k, int *x, int *y) {
  *x = (k % COLS) * CELL_W;
  *y = HEADER_H + (k / COLS - h->top) * CELL_H;
}

static void draw_cell(const home_t *h, int k) {
  int x, y;
  cell_box(h, k, &x, &y);
  if (y + CELL_H <= gfx_y0 || y >= gfx_y1) return;
  int game = h->item[k];
  bool sel = k == h->sel;
  if (sel) {
    gfx_rrect(x + 2, y + 1, CELL_W - 4, CELL_H - 2, 8, 0xFFFF, 256);
    gfx_rrect_outline(x + 2, y + 1, CELL_W - 4, CELL_H - 2, 8, 2, gfx_rgb(SELECT), 256);
  }
  int tx = x + (CELL_W - TILE) / 2, ty = y + 5;
  bool missing = game >= 0 && np_game_ram_missing(game);
  if (!np_draw_game_icon(game, tx, ty, TILE, 9, missing ? 160 : 0)) {
    gfx_rrect(tx, ty, TILE, TILE, 9, gfx_rgb(missing ? 0xB0B0B0 : tile_color(game)), 256);
    if (game < 0) {
      gfx_icon(&np_icon_gear, tx + (TILE - np_icon_gear.w) / 2, ty + (TILE - np_icon_gear.h) / 2, 0xFFFF, 256);
    } else {
      char ini[5];
      initials(np_games[game].title, ini);
      const np_font_t *f = gfx_text_width(&np_font_title, ini) <= TILE - 6 ? &np_font_title : &np_font_body;
      gfx_text_center(f, tx + TILE / 2, ty + TILE / 2 + f->ascent / 2 - 1, ini, 0xFFFF, 256);
    }
  }
  /* the name, cut to the cell */
  const char *title = item_title(game);
  char line[24];
  int n = 0;
  while (title[n] && n < (int)sizeof line - 1) line[n] = title[n], n++;
  line[n] = 0;
  while (n > 1 && gfx_text_width(&np_font_small, line) > CELL_W - 6) line[--n] = 0, line[n - 1] = '.';
  gfx_text_center(&np_font_small, x + CELL_W / 2, y + 64, line, gfx_rgb(INK), 256);
}

static void scene(void *ctx) {
  home_t *h = ctx;
  gfx_fill(0, gfx_y0, SCREEN_W, gfx_y1 - gfx_y0, gfx_rgb(BG));
  if (gfx_y0 < HEADER_H) {
    gfx_fill(0, 0, SCREEN_W, HEADER_H, gfx_rgb(HEADER));
    gfx_text_center(&np_font_body, SCREEN_W / 2, 15, "Play", 0xFFFF, 256);
    if (h->n > ROWS_SHOWN * COLS) { /* which rows are shown */
      char pos[8];
      int rows = (h->n + COLS - 1) / COLS, r = h->top + 1, i = 0;
      if (r >= 10) pos[i++] = (char)('0' + r / 10);
      pos[i++] = (char)('0' + r % 10);
      pos[i++] = '/';
      if (rows >= 10) pos[i++] = (char)('0' + rows / 10);
      pos[i++] = (char)('0' + rows % 10);
      pos[i] = 0;
      gfx_text_right(&np_font_small, SCREEN_W - 8, 15, pos, 0xFFFF, 256);
    }
  }
  int first = h->top * COLS, last = NP_MIN(h->n, (h->top + ROWS_SHOWN + 1) * COLS);
  for (int k = first; k < last; k++) draw_cell(h, k);
}

/* draws only the rows of cell k */
static void redraw_cell(home_t *h, int k) {
  int x, y;
  cell_box(h, k, &x, &y);
  int y0 = NP_MAX(y, HEADER_H), y1 = NP_MIN(y + CELL_H, SCREEN_H);
  if (y1 > y0) gfx_render(scene, h, y0, y1);
}

static int build_items(home_t *h) {
  h->n = 0;
  for (int i = 0; i < np_game_count && h->n < NP_MAX_GAMES; i++)
    if (np_game_installed(i)) h->item[h->n++] = (int8_t)i;
#if !NP_BUNDLE /* (NumPlay on the other calculators has no settings) */
  h->item[h->n++] = -1;
#endif
  return h->n;
}

static void keep_in_view(home_t *h) {
  int row = h->sel / COLS;
  if (row < h->top) h->top = row;
  if (row >= h->top + ROWS_SHOWN) h->top = row - ROWS_SHOWN + 1;
}

int np_home(int *selected, bool returning) {
  (void)returning;
  ui_init();
  home_t h = {0};
  build_items(&h);
  /* the game played last, or else the first game there is */
  for (int k = 0; k < h.n; k++)
    if (h.item[k] == *selected) h.sel = k;
  if (*selected == -1) h.sel = h.n - 1;
  keep_in_view(&h);
  gfx_render(scene, &h, 0, SCREEN_H);
  for (;;) {
    uint32_t pressed = ui_wait_key();
    int before = h.sel, top = h.top;
    if (pressed & K_LEFT) h.sel = h.sel > 0 ? h.sel - 1 : h.n - 1;
    if (pressed & K_RIGHT) h.sel = h.sel < h.n - 1 ? h.sel + 1 : 0;
    if (pressed & K_UP) h.sel = h.sel >= COLS ? h.sel - COLS : h.sel;
    if (pressed & K_DOWN) h.sel = NP_MIN(h.sel + COLS, h.n - 1);
    if (pressed & (K_HOME | K_BACK)) return -2;
    if (pressed & K_OK) {
      int item = h.item[h.sel];
      if (item < 0) {
        *selected = -1;
        return -1;
      }
      if (!np_game_ram_missing(item)) {
        *selected = item;
        return item;
      }
    }
    if (h.sel == before) continue;
    keep_in_view(&h);
    if (h.top != top) {
      gfx_render(scene, &h, 0, SCREEN_H);
    } else {
      redraw_cell(&h, before);
      redraw_cell(&h, h.sel);
    }
  }
}

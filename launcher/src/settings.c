/* Settings, in the home grid's style: a plain list of the installed games, each with Reset (its progress) and
 * Uninstall, then Reset all, then the credits. Nothing moves: the screen is drawn when a key changes it, and
 * between keys the app sleeps in the calculator's event loop. Reset and Uninstall ask first, with Cancel
 * selected: confirming takes Right then OK, so a stray OK can't erase anything. */
#include <string.h>
#include "sys.h"
#include "ui.h"
#include "game_icons.h"
#include "../../games/common/np_text.h"

#define BG 0xF4F4F4
#define HEADER 0xFFB734
#define INK 0x202124
#define GRAY 0x80868B
#define LINE 0xDADCE0
#define ROW_SEL 0xFFEBC4
#define DANGER 0xE5484D
#define HEADER_H 22
#define ROW_H 30
#define ROWS_SHOWN 7

static char *fmt_kb(char *out, uint32_t bytes) {
  uint32_t kb = (bytes + 1023) / 1024;
  char t[8];
  int n = 0;
  do t[n++] = (char)('0' + kb % 10);
  while (kb /= 10);
  char *o = out;
  while (n) *o++ = t[--n];
  strcpy(o, T(" KB"));
  return out;
}

static void header(const char *title, uint32_t color) {
  gfx_fill(0, 0, SCREEN_W, HEADER_H, gfx_rgb(color));
  gfx_text_center(&np_font_body, SCREEN_W / 2, 15, title, 0xFFFF, 256);
}

/* a flat button: filled with its colour when selected, else outlined */
static void button(int x, int y, int w, int h, const char *label, bool on, uint32_t color) {
  if (on) gfx_rrect(x, y, w, h, 6, gfx_rgb(color), 256);
  else gfx_rrect_outline(x, y, w, h, 6, 1, gfx_rgb(LINE), 256);
  const np_font_t *f = h >= 24 ? &np_font_body : &np_font_small;
  gfx_text_center(f, x + w / 2, y + h / 2 + (h >= 24 ? 5 : 4), label, on ? 0xFFFF : gfx_rgb(INK), 256);
}

/* ---------------------------------------------------------------- list */
enum { ROW_GAME, ROW_RESET_ALL };
typedef struct {
  int n, sel, top, action; /* action: on a game, 0 Reset, 1 Uninstall */
  int8_t kind[NP_MAX_GAMES + 1], game[NP_MAX_GAMES + 1];
  int ngames;
  const char *done;        /* what was just done (in the header until the next key) */
  char done_buf[48];
} list_t;

static void build_rows(list_t *l) {
  l->n = l->ngames = 0;
  for (int i = 0; i < np_game_count; i++)
    if (np_game_installed(i)) l->kind[l->n] = ROW_GAME, l->game[l->n++] = (int8_t)i, l->ngames++;
  l->kind[l->n++] = ROW_RESET_ALL;
  l->sel = NP_MIN(l->sel, l->n - 1);
}

/* keeps the selection in view; the credits take the place of one more row under the last */
static void scroll(list_t *l) {
  if (l->sel < l->top) l->top = l->sel;
  if (l->sel >= l->top + ROWS_SHOWN) l->top = l->sel - ROWS_SHOWN + 1;
  if (l->sel == l->n - 1) l->top = NP_MAX(0, l->n + 1 - ROWS_SHOWN);
}

static void list_scene(void *ctx) {
  list_t *l = ctx;
  gfx_fill(0, gfx_y0, SCREEN_W, gfx_y1 - gfx_y0, gfx_rgb(BG));
  if (gfx_y0 < HEADER_H) {
    header(l->done ? l->done : T("Settings"), HEADER);
    if (!l->done && l->ngames) {
      uint32_t total = 0;
      char kb[16];
      for (int i = 0; i < l->ngames; i++) total += np_game_size(l->game[i]);
      gfx_text_right(&np_font_small, SCREEN_W - 8, 15, fmt_kb(kb, total), 0xFFFF, 256);
    }
  }
  for (int r = 0; r <= ROWS_SHOWN; r++) {
    int i = l->top + r, y = HEADER_H + r * ROW_H;
    if (y >= gfx_y1 || y + ROW_H <= gfx_y0) continue;
    if (i == l->n) { /* the credits, under the last row */
      gfx_text_center(&np_font_small, SCREEN_W / 2, y + 14, "Play " NP_VERSION " - from NumPlay by Mason Chen",
                      gfx_rgb(GRAY), 256);
      gfx_text_center(&np_font_small, SCREEN_W / 2, y + 27, "github.com/Mason363/NumPlay", gfx_rgb(GRAY), 256);
      continue;
    }
    if (i > l->n) continue;
    bool on = i == l->sel;
    gfx_fill(0, y, SCREEN_W, ROW_H - 1, on ? gfx_rgb(ROW_SEL) : 0xFFFF);
    gfx_fill(0, y + ROW_H - 1, SCREEN_W, 1, gfx_rgb(LINE));
    if (l->kind[i] == ROW_RESET_ALL) {
      gfx_text(&np_font_body, 12, y + 20, T("Reset all games"), gfx_rgb(INK), 256);
      if (on) button(SCREEN_W - 76, y + 5, 68, 19, T("Reset"), true, HEADER);
      continue;
    }
    int game = l->game[i];
    np_draw_game_icon(game, 6, y + 4, NP_ICON, 4, 0);
    gfx_text(&np_font_body, 36, y + 20, np_games[game].title, gfx_rgb(INK), 256);
    if (on) {
      button(SCREEN_W - 148, y + 5, 60, 19, T("Reset"), l->action == 0, HEADER);
      button(SCREEN_W - 82, y + 5, 74, 19, T("Uninstall"), l->action == 1, DANGER);
    } else {
      char kb[16];
      gfx_text_right(&np_font_small, SCREEN_W - 10, y + 19, fmt_kb(kb, np_game_size(game)), gfx_rgb(GRAY), 256);
    }
  }
}

/* ---------------------------------------------------------------- the questions */
typedef struct {
  uint32_t color;
  const char *title, *body, *note;
  const char *yes;  /* NULL: only OK */
  bool choice;      /* false: Cancel */
  float progress;   /* < 0: no bar */
} dialog_t;

static void dialog_scene(void *ctx) {
  dialog_t *d = ctx;
  gfx_fill(0, gfx_y0, SCREEN_W, gfx_y1 - gfx_y0, gfx_rgb(BG));
  header(d->title, d->color);
  int y = gfx_paragraph(&np_font_body, SCREEN_W / 2, 70, 280, 17, d->body, gfx_rgb(INK), 256);
  if (d->note) gfx_paragraph(&np_font_small, SCREEN_W / 2, y + 8, 280, 13, d->note, gfx_rgb(GRAY), 256);
  if (d->progress >= 0) {
    gfx_rrect(40, 150, 240, 8, 4, gfx_rgb(LINE), 256);
    int w = (int)(240 * d->progress);
    if (w >= 8) gfx_rrect(40, 150, w, 8, 4, gfx_rgb(d->color), 256);
    return;
  }
  if (d->yes) {
    button(40, 196, 110, 28, T("Cancel"), !d->choice, 0x5F6368);
    button(170, 196, 110, 28, d->yes, d->choice, d->color);
  } else {
    button(110, 196, 100, 28, T("OK"), true, d->color);
  }
}

static void show(dialog_t *d) { gfx_render(dialog_scene, d, 0, SCREEN_H); }

/* true if confirmed: Right, then OK (Back, Home or OK on Cancel say no) */
static bool ask(dialog_t *d) {
  d->choice = false;
  d->progress = -1;
  show(d);
  for (;;) {
    uint32_t p = ui_wait_key();
    if (p & (K_BACK | K_HOME)) return false;
    if (p & K_OK) return d->choice;
    bool c = (p & K_RIGHT) ? true : (p & K_LEFT) ? false : d->choice;
    if (c != d->choice) d->choice = c, show(d);
  }
}

static void tell(dialog_t *d) {
  d->yes = NULL;
  d->progress = -1;
  show(d);
  while (!(ui_wait_key() & (K_OK | K_BACK | K_HOME))) {}
}

static void join(char *out, const char *a, const char *b, const char *c) {
  strcpy(out, a);
  strcat(out, b);
  strcat(out, c);
}

/* Reset (game >= 0) or Reset all (game < 0), after asking. */
static bool reset_flow(int game, list_t *l) {
  const char *name = game < 0 ? T("every game") : np_games[game].title;
  char title[64], body[200];
  join(title, T("Reset "), name, T("?"));
  join(body, T("This deletes the saved progress of "), name, T(": best scores, unlocked levels and settings."));
  dialog_t d = {HEADER, title, body, T("Games stay installed, and levels made in an editor are kept."), T("Reset"), 0, -1};
  if (!ask(&d)) return false;
  if (game >= 0) np_reset_game(game);
  else
    for (int i = 0; i < np_game_count; i++) np_reset_game(i);
  join(l->done_buf, game < 0 ? T("Every game") : name, T(" was reset"), "");
  l->done = l->done_buf;
  return true;
}

static dialog_t *active;
static void on_progress(int done, int total) {
  active->progress = total ? (float)done / total : 1;
  show(active);
}

/* Returns true if the game was uninstalled. */
static bool uninstall_flow(int game, list_t *l) {
  const char *name = np_games[game].title;
  char title[64], body[200];
  dialog_t d = {DANGER, T("Couldn't uninstall"), "", NULL, NULL, 0, -1};
  if (!np_uninstall_supported()) {
    d.body = T("Your calculator's software doesn't let apps uninstall parts of themselves. Update it at my.numworks.com, then try again.");
    tell(&d);
    return false;
  }
  if (!np_battery_ok()) {
    d.body = T("The battery is too low to safely erase flash memory. Plug in your calculator, then try again.");
    tell(&d);
    return false;
  }
  join(title, T("Uninstall "), name, T("?"));
  join(body, T("This deletes "), name, T(" and all of its saved progress."));
  d.title = title;
  d.body = body;
  d.note = T("To play it again, reinstall Play from my.numworks.com/apps. The other games keep their progress.");
  d.yes = T("Uninstall");
  if (!ask(&d)) return false;
  join(title, T("Uninstalling "), name, T("..."));
  d.body = T("Don't turn off your calculator.");
  d.note = NULL;
  d.progress = 0;
  active = &d;
  uint32_t freed = np_game_size(game);
  show(&d);
  int r = np_uninstall(game, on_progress);
  np_wait_release();
  if (r != NP_UNINSTALL_OK) {
    d.title = T("Couldn't uninstall");
    d.body = T("Something went wrong while erasing. To be safe, reinstall Play from my.numworks.com/apps.");
    tell(&d);
    return false;
  }
  char kb[16];
  join(l->done_buf, name, T(" removed, "), fmt_kb(kb, freed));
  strcat(l->done_buf, T(" freed"));
  l->done = l->done_buf;
  return true;
}

void np_settings(void) {
  ui_init();
  list_t l = {0};
  build_rows(&l);
  for (;;) {
    scroll(&l);
    gfx_render(list_scene, &l, 0, SCREEN_H);
    uint32_t p = ui_wait_key();
    l.done = NULL;
    if (p & (K_BACK | K_HOME)) return;
    int kind = l.kind[l.sel];
    if (p & K_UP) l.sel = l.sel > 0 ? l.sel - 1 : l.n - 1, l.action = 0;
    if (p & K_DOWN) l.sel = l.sel < l.n - 1 ? l.sel + 1 : 0, l.action = 0;
    if (kind == ROW_GAME && (p & (K_LEFT | K_RIGHT))) l.action = (p & K_RIGHT) != 0;
    if (!(p & K_OK) && !(kind == ROW_GAME && (p & K_BACKSPACE))) continue;
    if (kind == ROW_RESET_ALL) reset_flow(-1, &l);
    else if (l.action == 0 && !(p & K_BACKSPACE)) reset_flow(l.game[l.sel], &l);
    else if (uninstall_flow(l.game[l.sel], &l)) build_rows(&l);
    np_wait_release();
  }
}

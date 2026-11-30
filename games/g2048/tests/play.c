/* 2048 on a computer, with the sanitizers (make test):
 *
 *   - the rules on the game's own board: a line slides and each pair joins once ([2,2,2,2] -> [4,4]), the
 *     score goes up by what joined, nothing moves (no new tile, no move counted) when nothing changes, a new
 *     tile is a 2 or a 4 on an empty cell, 2048 (512 on 3 x 3) wins once, a full board with no pair ends it,
 *     Undo puts back the board, the score and the tile that came; every size from 3 x 3 to 6 x 6;
 *   - the save: a game in progress and the best scores come back for each size, and a save with damaged,
 *     cut, old or foreign bytes loads as a game this game could have made (or nothing);
 *   - 300 runs of 3000 frames of the app with random keys (from a fresh RAM each, the save kept between them
 *     and sometimes damaged), the screen checked for rectangles off it;
 *   - frame pacing: every frame sleeps (about 16 ms a frame), none waits busy. */
#include "host.h"
#define main game_main
#include "../src/main.c"
#undef main

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* ---------------------------------------------------------------- the rules */
static void set_board(int size, const uint8_t *e) { /* a board of size x size, the exponents in reading order */
  n = size, gb = board_geo(n, 201, 120, 226);
  for (int i = 0; i < 36; i++) cell[i] = i < n * n ? e[i] : 0, fx[i] = 0;
  score = moves = 0, can_undo = won = over = false, ov = O_NONE;
}
/* the board after a move, without the tile that came (*spawned: where it came, or -1) */
static void without_new(uint8_t *out, int *spawned) {
  *spawned = -1;
  for (int i = 0; i < n * n; i++) {
    out[i] = cell[i];
    if (fx[i] == 2) *spawned = i, out[i] = 0;
  }
}
static bool same(const uint8_t *a, const uint8_t *b, int k) { return !memcmp(a, b, (size_t)k); }

static void rules(void) {
  int top;
  uint8_t after[36];
  int sp;
  /* a row of four 2s: two 4s, 8 points; the new tile on an empty cell, a 2 or a 4 */
  static const uint8_t r1[16] = {1, 1, 1, 1};
  set_board(4, r1);
  CHECK(move(0, &top), "[2,2,2,2] left should move");
  without_new(after, &sp);
  static const uint8_t r1l[16] = {2, 2};
  CHECK(same(after, r1l, 16), "[2,2,2,2] left -> [4,4]: %d %d %d %d", after[0], after[1], after[2], after[3]);
  CHECK(score == 8 && moves == 1 && top == 2, "score %u moves %u top %d", score, moves, top);
  CHECK(sp >= 2 && (cell[sp] == 1 || cell[sp] == 2), "the new tile: at %d, %d", sp, sp >= 0 ? cell[sp] : -1);
  /* each tile joins once a move: [2,2,4,_] left -> [4,4]; [4,_,4,8] right -> [_,_,8,8] */
  static const uint8_t r2[16] = {1, 1, 2, 0, 2, 0, 2, 3};
  set_board(4, r2);
  CHECK(move(0, &top), "left");
  without_new(after, &sp);
  CHECK(after[0] == 2 && after[1] == 2 && after[2] == 0 && after[4] == 3 && after[5] == 3 && score == 4 + 8,
        "[2,2,4] / [4,_,4,8] left: %d %d %d / %d %d score %u", after[0], after[1], after[2], after[4], after[5], score);
  set_board(4, r2);
  CHECK(move(3, &top), "right");
  without_new(after, &sp);
  CHECK(after[3] == 2 && after[2] == 2 && after[1] == 0 && after[7] == 3 && after[6] == 3 && after[5] == 0,
        "[2,2,4,_] / [4,_,4,8] right: %d %d %d %d / %d %d %d %d", after[0], after[1], after[2], after[3], after[4],
        after[5], after[6], after[7]);
  /* the end the tiles go to joins first: [2,2,2,_] right -> [_,_,2,4] */
  static const uint8_t r3[16] = {1, 1, 1, 0};
  set_board(4, r3);
  move(3, &top);
  without_new(after, &sp);
  CHECK(after[3] == 2 && after[2] == 1 && after[1] == 0 && after[0] == 0, "[2,2,2] right: %d %d %d %d", after[0],
        after[1], after[2], after[3]);
  /* columns: up and down */
  static const uint8_t c1[16] = {1, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0};
  set_board(4, c1);
  move(1, &top);
  without_new(after, &sp);
  CHECK(after[0] == 2 && after[4] == 3 && after[8] == 0 && score == 4 + 8, "column up: %d %d %d", after[0], after[4],
        after[8]);
  set_board(4, c1);
  move(2, &top);
  without_new(after, &sp);
  CHECK(after[12] == 3 && after[8] == 2 && after[4] == 0, "column down: %d %d %d", after[4], after[8], after[12]);
  /* nothing changes: no move, no tile, no score */
  static const uint8_t stuck[16] = {1, 2, 0, 0, 3, 4, 0, 0, 5, 6, 0, 0, 7, 8, 0, 0};
  set_board(4, stuck);
  uint32_t s0 = seed;
  CHECK(!move(0, &top) && !move(1, &top), "nothing to slide left or up");
  CHECK(score == 0 && moves == 0 && seed == s0 && !memcmp(cell, stuck, 16) && !can_undo, "a move that moves nothing");
  CHECK(move(3, &top), "but right moves");
  /* game over: full, no pair side by side; a pair left is a move */
  static const uint8_t full[16] = {1, 2, 1, 2, 2, 1, 2, 1, 1, 2, 1, 2, 2, 1, 2, 1};
  set_board(4, full);
  CHECK(!can_move(), "a full board with no pair is over");
  for (int d = 0; d < 4; d++) CHECK(!move(d, &top), "no move %d on it", d);
  set_board(4, full);
  cell[15] = 2;
  CHECK(can_move(), "a pair (across) can still join");
  set_board(4, full);
  cell[15] = 0;
  CHECK(can_move(), "an empty cell is a move");
  /* the last move fills the board with no pair: the game says so (and keeps the game no more) */
  sv = (typeof(sv)){0}, sv.size = 1;
  static const uint8_t last[16] = {1, 2, 1, 2, 2, 1, 2, 1, 3, 2, 1, 2, 4, 5, 6, 0};
  set_board(4, last);
  scene = 1;
  game_keys(1ull << eadk_key_right); /* the last row slides right, a 2 or a 4 comes in its corner: no pair */
  CHECK(cell[13] == 4 && cell[15] == 6 && (cell[12] == 1 || cell[12] == 2), "the last row: %d %d %d %d", cell[12],
        cell[13], cell[14], cell[15]);
  CHECK(over && ov == O_OVER && !(sv.flags[1] & 1), "a full board after a move: game over (ov %d)", ov);
  /* 2048 wins once, on 4 x 4 and up; 512 on 3 x 3 */
  static const uint8_t w4[16] = {10, 10};
  set_board(4, w4);
  game_keys(1ull << eadk_key_left);
  CHECK(won && ov == O_WIN && cell[0] == 11, "1024 + 1024: won");
  ov = O_NONE;
  static const uint8_t w4b[16] = {11, 0, 0, 0, 10, 10};
  for (int i = 0; i < 16; i++) cell[i] = w4b[i];
  game_keys(1ull << eadk_key_left);
  CHECK(ov == O_NONE, "the second 2048 says nothing");
  static const uint8_t w3[9] = {8, 8};
  set_board(3, w3);
  game_keys(1ull << eadk_key_left);
  CHECK(won && ov == O_WIN, "3 x 3: 512 wins");
  static const uint8_t w5[25] = {8, 8};
  set_board(5, w5);
  game_keys(1ull << eadk_key_left);
  CHECK(!won && ov == O_NONE, "5 x 5: 512 does not win");
  /* the largest tiles: 2^30 stays apart, the score stops at its most */
  static const uint8_t big[16] = {30, 30, 29, 29};
  set_board(4, big);
  score = 0xFFFFFFF0u;
  CHECK(move(0, &top), "2^29 pair moves");
  without_new(after, &sp);
  CHECK(after[0] == 30 && after[1] == 30 && after[2] == 30 && score == 0xFFFFFFFFu, "2^30s stay apart: %d %d %d, %u",
        after[0], after[1], after[2], score);
  /* Undo: the board, the score, the moves, and the same tile again after the same move */
  static const uint8_t u[16] = {1, 1, 0, 0, 0, 2, 0, 0};
  set_board(4, u);
  scene = 1;
  game_keys(1ull << eadk_key_left);
  uint8_t first[36];
  memcpy(first, cell, 36);
  uint32_t sc = score;
  CHECK(can_undo && sc == 4, "a move to undo");
  game_keys(1ull << eadk_key_backspace);
  CHECK(!memcmp(cell, u, 16) && score == 0 && moves == 0 && !can_undo, "undone");
  game_keys(1ull << eadk_key_left);
  CHECK(!memcmp(cell, first, 36) && score == sc, "the same move again brings the same tile");
  /* the new tiles: on empty cells only, a 4 about one time in ten */
  int fours = 0, total = 0;
  for (int t = 0; t < 4000; t++) {
    static const uint8_t e[16] = {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2};
    set_board(4, e);
    spawn();
    for (int i = 0; i < 16; i++)
      if (fx[i] == 2) {
        total++, fours += cell[i] == 2;
        CHECK(!e[i] && (cell[i] == 1 || cell[i] == 2), "spawn at %d", i);
      }
  }
  CHECK(total == 4000 && fours > 280 && fours < 520, "4s: %d of %d", fours, total);
  /* a game from the start, every size: two tiles, and moves until it ends, nothing off the board */
  for (int s = 0; s < 4; s++) {
    sv = (typeof(sv)){0}, sv.size = (uint8_t)s;
    start(true);
    int tiles = 0;
    for (int i = 0; i < 36; i++) {
      tiles += cell[i] != 0;
      CHECK(i < n * n || !cell[i], "a tile off the %dx%d board", n, n);
    }
    CHECK(n == s + 3 && tiles == 2 && score == 0, "a new %dx%d game: %d tiles", n, n, tiles);
    for (int m = 0; m < 20000 && !over; m++) {
      uint32_t before = score;
      int t0 = 0, t1 = 0;
      for (int i = 0; i < 36; i++) t0 += cell[i] != 0;
      bool moved = move((int)(rnd() % 4), &top);
      for (int i = 0; i < 36; i++) {
        t1 += cell[i] != 0;
        CHECK(i < n * n || !cell[i], "a tile off the board");
      }
      CHECK(score >= before && (!moved || t1 <= t0 + 1), "tiles %d -> %d", t0, t1);
      if (!can_move()) over = true;
    }
    CHECK(over || s >= 2, "a %dx%d game of random moves should end", n, n);
  }
}

/* ---------------------------------------------------------------- the save */
static bool save_sane(void) { /* what load() leaves: a save this game could have written */
  if (sv.size > 3) return false;
  for (int s = 0; s < 4; s++) {
    int k = s + 3, tiles = 0;
    if (sv.flags[s] > 3 || sv.best[s] < sv.score[s]) return false;
    for (int i = 0; i < k * k; i++) {
      uint8_t e = sv.cells[cells_at[s] + i];
      if (e > 30 || (!(sv.flags[s] & 1) && e)) return false;
      tiles += e != 0;
    }
    if ((sv.flags[s] & 1) && !tiles) return false;
  }
  return true;
}
static void saves(void) {
  memset(host_fs, 0, sizeof host_fs);
  /* nothing saved: 4 x 4, nothing to continue */
  load();
  CHECK(sv.size == 1 && !sv.flags[0] && !sv.flags[1] && !sv.best[1], "no save: a fresh start");
  /* a game in progress on 5 x 5, best scores on each size: back as they were */
  sv.size = 2;
  start(true);
  for (int m = 0; m < 30; m++) move(m % 4, &(int){0});
  uint8_t board5[36];
  memcpy(board5, cell, 36);
  uint32_t sc = score, mv = moves;
  store();
  sv.best[0] = 1234, sv.best[3] = 99999;
  save();
  typeof(sv) was = sv;
  memset(&sv, 0, sizeof sv);
  load();
  CHECK(!memcmp(&sv, &was, sizeof sv), "the save should come back as written");
  start(false);
  CHECK(n == 5 && !memcmp(cell, board5, 36) && score == sc && moves == mv, "the 5x5 game continues");
  CHECK(sv.best[0] == 1234 && sv.best[3] == 99999 && sv.best[2] >= sc, "the best scores");
  /* a finished game is not kept */
  over = true;
  store();
  CHECK(!(sv.flags[2] & 1), "a finished game is dropped");
  /* damaged: every byte, a few ways; cut short; longer; another version or file */
  over = false;
  start(false);
  store();
  save();
  uint32_t len = 0;
  const uint8_t *d = ef_read(SAVE_NAME, &len);
  uint8_t good[sizeof sv];
  CHECK(d && len == sizeof sv, "saved: %u bytes", len);
  memcpy(good, d, sizeof good);
  for (unsigned i = 0; i < sizeof good; i++)
    for (int v = 0; v < 4; v++) {
      uint8_t bad[sizeof good];
      memcpy(bad, good, sizeof bad);
      bad[i] = v == 0 ? 0xFF : v == 1 ? (uint8_t)(bad[i] ^ 0x80) : v == 2 ? 31 : (uint8_t)(bad[i] + 1);
      ef_write(SAVE_NAME, bad, sizeof bad);
      load();
      CHECK(save_sane(), "byte %u damaged (%d): not a save the game could make", i, v);
      for (int s = 0; s < 4; s++) { /* and each size plays from it */
        sv.size = (uint8_t)s;
        start(false);
        int top;
        for (int m = 0; m < 4; m++) move(m, &top);
      }
    }
  static const uint32_t cuts[] = {0, 1, 2, 10, sizeof good - 1, sizeof good + 1, sizeof good + 40};
  for (unsigned c = 0; c < sizeof cuts / sizeof cuts[0]; c++) {
    uint8_t buf2[sizeof good + 40];
    memset(buf2, 0x5A, sizeof buf2);
    memcpy(buf2, good, cuts[c] < sizeof good ? cuts[c] : sizeof good);
    ef_write(SAVE_NAME, buf2, cuts[c]);
    memset(&sv, 0x77, sizeof sv);
    load();
    CHECK(sv.size == 1 && !sv.flags[1] && !sv.best[1] && save_sane(), "a save of %u bytes: a fresh start", cuts[c]);
  }
  uint8_t old[sizeof good];
  memcpy(old, good, sizeof old);
  old[1] = 0; /* another version */
  ef_write(SAVE_NAME, old, sizeof old);
  load();
  CHECK(sv.size == 1 && !sv.flags[2] && !sv.best[0], "another version: a fresh start");
  /* random garbage of the right size */
  uint32_t r = 77;
  for (int t = 0; t < 2000; t++) {
    uint8_t g[sizeof good];
    for (unsigned i = 0; i < sizeof g; i++) r = r * 1103515245u + 12345u, g[i] = (uint8_t)(r >> 16);
    g[0] = '2', g[1] = 1;
    if (t & 1) for (unsigned i = 56; i < sizeof g; i++) g[i] %= 33; /* (often a board under 2^31) */
    ef_write(SAVE_NAME, g, sizeof g);
    load();
    CHECK(save_sane(), "garbage %d: not a save the game could make", t);
    start(false);
    int top;
    for (int m = 0; m < 8; m++) move(m & 3, &top);
    store();
  }
  memset(host_fs, 0, sizeof host_fs);
}

/* ---------------------------------------------------------------- the app, with random keys */
static const int keyset[] = {eadk_key_left, eadk_key_right, eadk_key_up, eadk_key_down, eadk_key_left, eadk_key_right,
                             eadk_key_up, eadk_key_down, eadk_key_four, eadk_key_six, eadk_key_two, eadk_key_eight,
                             eadk_key_ok, eadk_key_ok, eadk_key_exe, eadk_key_back, eadk_key_backspace,
                             eadk_key_backspace};
static void after_run(void) { /* what main() left: the save is one the game could have made */
  uint32_t len = 0;
  const uint8_t *d = ef_read(SAVE_NAME, &len);
  if (!d || len != sizeof sv) {
    host_problem("no save after the run");
    return;
  }
  memcpy(&sv, d, sizeof sv);
  if (sv.magic != '2' || sv.version != 1 || !save_sane()) {
    host_problem("the save after the run is not sane: size %d flags %d %d %d %d best/score %u/%u %u/%u %u/%u %u/%u", sv.size,
                 sv.flags[0], sv.flags[1], sv.flags[2], sv.flags[3], sv.best[0], sv.score[0], sv.best[1], sv.score[1],
                 sv.best[2], sv.score[2], sv.best[3], sv.score[3]);
    for (int s = 0; s < 4; s++) {
      printf("size %d:", s + 3);
      for (int i = 0; i < (s + 3) * (s + 3); i++) printf(" %d", sv.cells[cells_at[s] + i]);
      printf("\n");
    }
  }
  if (scene && !over && sv.flags[n - 3] != (won ? 3 : 1)) host_problem("the game in progress was not kept");
}
static uint64_t no_keys(uint32_t f) { return 0; }
static uint64_t pacing_keys(uint32_t f) { /* OK (a game), then arrows, a key a few frames */
  static const int k[] = {eadk_key_left, eadk_key_up, eadk_key_right, eadk_key_down};
  if (f >= 10 && f < 14) return 1ull << eadk_key_ok;
  return f > 30 && f % 9 < 2 ? 1ull << k[f / 9 % 4] : 0;
}
static void app(void) {
  host_init();
  memset(hs->disk, 0, sizeof hs->disk);
  /* frame pacing: idle on the title, then playing */
  CHECK(host_run(600, no_keys, 3, after_run), "idle: %s", hs->msg);
  CHECK(hs->nosleep == 0 && hs->multisleep == 0 && hs->sleeps >= 600 && hs->slept / hs->sleeps == 13,
        "idle: %u frames, %u sleeps of %u ms in all", hs->frames, hs->sleeps, hs->slept);
  CHECK(host_run(3000, pacing_keys, 3, after_run), "playing: %s", hs->msg);
  CHECK(hs->nosleep == 0 && hs->multisleep == 0 && hs->overlong == 0 && hs->sleeps >= 3000,
        "playing: %u frames, %u without a sleep, %u sleeps (%u ms)", hs->frames, hs->nosleep, hs->sleeps, hs->slept);
  printf("pacing: %u frames, %u sleeps, %.1f ms asleep a frame (3 ms of work), %u pixels a frame\n", hs->frames,
         hs->sleeps, (double)hs->slept / hs->frames, hs->pixels / hs->frames);
  /* random keys */
  uint32_t frames = 0, quits = 0, r = 99;
  for (int run = 0; run < 300; run++) {
    r = r * 1664525u + 1013904223u;
    if (r % 8 == 0 && run) { /* the save damaged in between */
      uint32_t len = 0;
      memcpy(host_fs, hs->disk, sizeof host_fs);
      uint8_t *d = (uint8_t *)ef_read(SAVE_NAME, &len);
      if (d && len) d[(r >> 8) % len] ^= (uint8_t)(1 + (r >> 20) % 255);
      memcpy(hs->disk, host_fs, sizeof host_fs);
    }
    host_random_setup((uint32_t)run + 1, keyset, (int)(sizeof keyset / sizeof keyset[0]));
    bool ok = host_run(3000, host_random_keys, 1 + r % 6, after_run);
    CHECK(ok, "random run %d: %s", run, hs->msg);
    CHECK(hs->nosleep == 0 && hs->multisleep == 0, "random run %d: %u frames without a sleep", run, hs->nosleep);
    frames += hs->frames, quits += hs->launches - 1;
    if (!ok) break;
  }
  printf("random keys: 300 runs, %u frames (left through Quit game and opened again %u times)\n", frames, quits);
}

int main(void) {
  host_init();
  app(); /* first: each run's RAM is this process's, as the game has not touched it yet */
  font_init();
  rules();
  saves();
  printf(fails ? "2048: FAILED (%d)\n" : "2048: ok\n", fails);
  return fails != 0;
}

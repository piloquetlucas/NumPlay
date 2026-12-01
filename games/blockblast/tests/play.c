/* Block Blast on a computer, with the sanitizers (make test):
 *
 *   - the shapes decoded from the Python (37, their weights, all inside their box), fits / anyfit / full lines;
 *   - the score: a block a cell, 80 a line, 50 times the combo from the second clear in a row, the combo kept
 *     over two placements without a clear and lost at the third;
 *   - newset: on boards where some set of three fits one after the other, the set it deals does (and its three
 *     colours differ);
 *   - the save: the best score is written, read back, and a damaged save reads as no best;
 *   - 150 runs of 3000 frames with random keys (the RAM fresh each, the file kept): the screen checked for
 *     rectangles off it, games played to "PLUS DE PLACE" and again;
 *   - sleeping: every frame sleeps; left alone, the game waits in the event loop (over 95% of the time).
 *
 * build/play screen < scenario: the screen (320 x 222 RGB565) after a scenario, for tests/screen.py, which
 * draws the same with the Python game and compares; build/play newset SEED BOARD: newset's set, the same. */
#include "host.h"

static uint32_t events, gameovers;
/* the event loop: sleeps (10 ms at most, as the emulator), then the keys held are new */
eadk_event_t eadk_event_get(int32_t *timeout) {
  int32_t ms = *timeout > 10 ? 10 : *timeout < 1 ? 1 : *timeout;
  eadk_timing_msleep((uint32_t)ms);
  *timeout -= ms;
  events++;
  uint64_t k = host_frame >= host_budget ? 1ull << eadk_key_home : host_keys ? host_keys(host_frame) : 0;
  return k ? (eadk_event_t)__builtin_ctzll(k) : 216;
}
#define BB_FRAME() eadk_display_wait_for_vblank()
#define BB_GAMEOVER() (gameovers++)
#define main game_main
#include "../src/main.c"
#undef main

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* ---------------------------------------------------------------- the shapes and the board */
static void shapes(void) {
  static const uint8_t wt[37] = {4, 5, 5, 5, 5, 3, 3, 2, 2, 6, 3, 3, 3, 3, 3, 3, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
                                 2, 2, 2, 2, 2, 2, 2, 2};
  int sum = 0;
  CHECK(NSHAPES == 37, "%d shapes", NSHAPES);
  for (int s = 0; s < NSHAPES; s++) {
    sum += WT[s];
    CHECK(WT[s] == wt[s], "shape %d weighs %d", s, WT[s]);
    int w = SW(s), h = SHh(s);
    uint64_t box = 0;
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) box |= 1ull << (y * 8 + x);
    CHECK(SH_MASK[s] && !(SH_MASK[s] & ~box), "shape %d outside its %dx%d box", s, w, h);
    uint64_t rows = 0, cols = 0; /* every row and column of its box used */
    for (uint64_t m = SH_MASK[s]; m; m &= m - 1) rows |= 1ull << (ctz(m) / 8), cols |= 1ull << (ctz(m) % 8);
    CHECK(rows == (1ull << h) - 1 && cols == (1ull << w) - 1, "shape %d does not fill its box", s);
    for (int t = 0; t < s; t++) CHECK(SH_MASK[t] != SH_MASK[s], "shapes %d and %d alike", t, s);
  }
  CHECK(sum == TW && TW == 101, "weights %d / %d", sum, TW);
  /* the 1x1, the 3x3 and the 5-long ones */
  CHECK(SH_MASK[0] == 1 && SH_WH[0] == 0x11, "shape 0");
  CHECK(SH_MASK[10] == 0x70707 && SH_WH[10] == 0x33, "shape 10: the 3x3");
  CHECK(SH_MASK[7] == 0x1F && SH_MASK[8] == 0x101010101ull, "shapes 7, 8: the 5-long");

  uint64_t b = 0;
  CHECK(anyfit(b, 10) == 0, "3x3 on an empty board");
  b = 0xFFull; /* the top row full */
  uint64_t L;
  CHECK(fl(b, &L) == 1 && L == 0xFF, "one full row");
  b = 0xFFFFFFFFull; /* the top four */
  CHECK(fl(b, &L) == 4 && anyfit(b, 8) < 0 && anyfit(b, 6) == 32, "5-high cannot, 4-high fits under the rows");
  b = 0x0101010101010101ull | 0xFF00; /* column 0 and row 1 */
  CHECK(fl(b, &L) == 2 && L == b, "a row and a column: %d", fl(b, &L));
  CHECK(!fits(b, 9, 0, 2) && fits(b, 9, 1, 2) && !fits(b, 9, 1, 0), "2x2 fits");
  b = ~0ull & ~(1ull << 63); /* one hole, bottom right */
  CHECK(anyfit(b, 0) == 63 && anyfit(b, 1) < 0, "the last hole");
  CHECK(fl(b, &L) == 14, "14 full lines but the last row and column: %d", fl(b, &L));
}

/* ---------------------------------------------------------------- the score */
static void place(int shape, int x, int y) {
  PS[0] = (int8_t)shape, PCOL[0] = 2, sel = 0, gx = x, gy = y;
  pv();
  pl();
  up();
}
static void scoring(void) {
  for (int k = 0; k < 64; k++) B[k] = 0;
  sc = sw = be = 0, cm = sn = 0, ANs = -1, DR[2] = 0, FR = 0, pq = false;
  place(10, 0, 0); /* 9 cells */
  CHECK(sc == 9 && cm == 0, "a 3x3: %u", sc);
  place(10, 3, 0);
  place(1, 6, 0); /* 2 in row 0: row 0 cleared (the 3x3s fill rows 0-2 to x = 5, the bar ends row 0) */
  CHECK(sc == 9 + 9 + 2 + 80 && cm == 1, "a line: %u cm %d", sc, cm);
  CHECK(B[0] == 0 && B[8] != 0 && B[6] == 0, "row 0 cleared");
  place(4, 6, 1); /* vertical 3 at x 6 rows 1-3: no line */
  CHECK(sc == 100 + 3 && cm == 1 && sn == 1, "no line: %u cm %d sn %d", sc, cm, sn);
  place(0, 7, 1); /* row 1: 0-5 from the 3x3s, 6, 7: a line, the second clear in a row: combo 2 */
  CHECK(sc == 103 + 1 + 80 + 100 && cm == 2 && sn == 0, "combo 2: %u cm %d", sc, cm);
  place(0, 7, 2); /* row 2: a line again, combo 3 */
  CHECK(sc == 284 + 1 + 80 + 150 && cm == 3, "combo 3: %u cm %d", sc, cm);
  CHECK(be == sc, "the best follows: %u", be);
  uint32_t s0 = sc;
  place(0, 0, 7), place(0, 1, 7);
  CHECK(cm == 3 && sn == 2, "two without a clear: the combo kept");
  place(0, 2, 7);
  CHECK(cm == 0 && sn == 3 && sc == s0 + 3, "the third without a clear: no combo");
  /* two lines at once: rows 5 and 6 but one cell each */
  for (int k = 0; k < 64; k++) B[k] = 0;
  for (int k = 40; k < 56; k++) B[k] = (uint8_t)(k % 8 != 3 ? 1 : 0);
  sc = 0, cm = 0;
  place(2, 3, 5);
  CHECK(sc == 2 + 160 && cm == 1, "two lines: %u", sc);
  /* a row and a column */
  for (int k = 0; k < 64; k++) B[k] = (uint8_t)((k / 8 == 4 || k % 8 == 4) && k != 36);
  sc = 0, cm = 1;
  place(0, 4, 4);
  CHECK(sc == 1 + 160 + 100 && cm == 2 && occ() == 0, "a row and a column, combo 2: %u", sc);
}

/* ---------------------------------------------------------------- newset */
static bool solvable(const int *s, uint64_t b0) {
  static const char ORD[] = "012021102120201210";
  for (int q = 0; q < 18; q += 3) {
    uint64_t b = b0, L;
    bool ok = true;
    for (int i = 0; i < 3 && ok; i++) {
      int S = s[ORD[q + i] - '0'], p = anyfit(b, S);
      if (p < 0) ok = false;
      else b |= SH_MASK[S] << p, fl(b, &L), b &= ~L;
    }
    if (ok) return true;
  }
  return false;
}
static void newsets(void) {
  uint32_t r = 12345;
  int tried = 0, dealt_ok = 0, hard = 0;
  for (int n = 0; n < 3000; n++) {
    uint64_t b = 0;
    int fill = n % 50;
    for (int k = 0; k < 64; k++) {
      r = r * 1103515245u + 12345u;
      if ((int)(r >> 16) % 64 < fill) b |= 1ull << k;
    }
    uint64_t L;
    fl(b, &L), b &= ~L;
    for (int k = 0; k < 64; k++) B[k] = (uint8_t)(b >> k & 1);
    seed = r | 1;
    newset();
    int s[3] = {PS[0], PS[1], PS[2]};
    CHECK(PCOL[0] != PCOL[1] && PCOL[1] != PCOL[2] && PCOL[0] != PCOL[2] && PCOL[0] < 7 && PCOL[1] < 7 && PCOL[2] < 7,
          "colours %d %d %d", PCOL[0], PCOL[1], PCOL[2]);
    for (int i = 0; i < 3; i++) CHECK(s[i] >= 0 && s[i] < NSHAPES, "shape %d", s[i]);
    /* a board where most random sets work: the set dealt must */
    int good = 0;
    for (int t = 0; t < 20; t++) {
      int u[3];
      for (int i = 0; i < 3; i++) {
        int x = (int)(rnd() % TW), j = 0;
        while (x >= WT[j]) x -= WT[j++];
        u[i] = j;
      }
      good += solvable(u, b);
    }
    if (good >= 10) {
      tried++;
      dealt_ok += solvable(s, b);
    } else if (good) hard++;
  }
  CHECK(tried > 1000 && dealt_ok == tried, "newset: %d of %d boards with an easy set dealt one", dealt_ok, tried);
  printf("newset: %d boards dealt a set that fits (and %d harder boards)\n", tried, hard);
}

/* ---------------------------------------------------------------- whole runs */
static const int KSET[] = {eadk_key_left, eadk_key_right, eadk_key_up, eadk_key_down, eadk_key_shift, eadk_key_alpha,
                           eadk_key_xnt, eadk_key_exp, eadk_key_log, eadk_key_sine, eadk_key_cosine, eadk_key_tangent,
                           eadk_key_one, eadk_key_two, eadk_key_three, eadk_key_ok, eadk_key_ok, eadk_key_exe,
                           eadk_key_ok, eadk_key_backspace};
static uint64_t ok_keys(uint32_t f) { return f % 20 == 10 ? 1ull << eadk_key_ok : 0; } /* OK every 20 frames */
static uint64_t no_keys(uint32_t f) { return 0; }
static void keep(void) { hs->user[0] = be, hs->user[1] = gameovers, hs->user[2] = events, hs->user[3] = sc; }
static uint32_t best_on_disk(void) {
  memcpy(host_fs, hs->disk, sizeof host_fs);
  uint32_t n = 0;
  const uint8_t *d = ef_read(SAVE_NAME, &n);
  return d && n == 8 && d[0] == 'B' && d[1] == 'B' && d[2] == 1 ? d[4] | d[5] << 8 | d[6] << 16 | (uint32_t)d[7] << 24
                                                                : 0xFFFFFFFFu;
}
static void runs(void) {
  host_init();
  /* the save: places pieces with OK, Home: the best written; then read back */
  memset(hs->disk, 0, sizeof hs->disk);
  CHECK(host_run(400, ok_keys, 3, keep), "OK run: %s", hs->msg);
  uint32_t b1 = best_on_disk();
  CHECK(b1 == hs->user[0] && b1 > 0 && b1 != 0xFFFFFFFFu, "the best saved: %u (game %u)", b1, hs->user[0]);
  CHECK(host_run(50, no_keys, 3, keep), "idle run: %s", hs->msg);
  CHECK(hs->user[0] == b1 && best_on_disk() == b1, "the best read back: %u, %u", hs->user[0], best_on_disk());
  /* a damaged save: no best */
  memcpy(host_fs, hs->disk, sizeof host_fs);
  ef_write(SAVE_NAME, "XX\1\0\7\0\0\0", 8);
  memcpy(hs->disk, host_fs, sizeof host_fs);
  CHECK(host_run(50, no_keys, 3, keep), "damaged run: %s", hs->msg);
  CHECK(hs->user[0] == 0, "a damaged save read as best %u", hs->user[0]);

  /* left alone: sleeping in the event loop */
  CHECK(host_run(3000, no_keys, 0, keep), "idle: %s", hs->msg);
  CHECK(hs->user[2] > 2000 && hs->nosleep == 0 && hs->pixels < 250000, "idle: %u events, %u frames without sleep", hs->user[2], hs->nosleep);
  printf("idle: %u frames, %u sleeps (%u ms), %u in the event loop, %u px drawn\n", hs->frames, hs->sleeps, hs->slept,
         hs->user[2], hs->pixels);

  /* random keys */
  uint32_t overs = 0, frames = 0, launches = 0;
  for (int i = 0; i < 150; i++) {
    host_random_setup((uint32_t)i + 1, KSET, (int)(sizeof KSET / sizeof KSET[0]));
    bool ok = host_run(3000, host_random_keys, 3, keep);
    CHECK(ok && !hs->bad_rects && !hs->nosleep, "random run %d: %s (%u rects off the screen, %u frames without sleep)",
          i, hs->msg, hs->bad_rects, hs->nosleep);
    if (!ok) break;
    overs += hs->user[1], frames += hs->frames, launches += hs->launches;
  }
  CHECK(overs > 3, "random play: only %u games over", overs);
  printf("random play: %u frames, %u games over\n", frames, overs);
}

/* ---------------------------------------------------------------- tests/screen.py's side */
static void screen_mode(void) {
  /* lines: "B" 64 numbers; "P" 3 x (shape colour); "S" sc sw be cm; then ops: scr, pk i, mv x y (sel set),
     pu g, over; "end" */
  char w[16];
  host_init();
  hs->msg[0] = 0;
  while (scanf("%15s", w) == 1) {
    if (!strcmp(w, "B"))
      for (int k = 0; k < 64; k++) { int v; if (scanf("%d", &v) == 1) B[k] = (uint8_t)v; }
    else if (!strcmp(w, "P"))
      for (int i = 0; i < 3; i++) { int s, c; if (scanf("%d %d", &s, &c) == 2) PS[i] = (int8_t)s, PCOL[i] = (uint8_t)c; }
    else if (!strcmp(w, "S")) {
      unsigned a, b, c; int d;
      if (scanf("%u %u %u %d", &a, &b, &c, &d) == 4) sc = a, sw = b, be = c, cm = d;
    } else if (!strcmp(w, "scr")) scr();
    else if (!strcmp(w, "pk")) { int i; if (scanf("%d", &i) == 1) pk(i); }
    else if (!strcmp(w, "sel")) { int i; if (scanf("%d", &i) == 1) sel = i; }
    else if (!strcmp(w, "mv")) { int x, y; if (scanf("%d %d", &x, &y) == 2) gx = x, gy = y, pv(); }
    else if (!strcmp(w, "pl")) pl();
    else if (!strcmp(w, "pu")) { unsigned g; if (scanf("%u", &g) == 1) pu(g); }
    else if (!strcmp(w, "up")) up();
    else if (!strcmp(w, "over")) {
      sw = sc, st(99), AN = 0, ANs = -1, FR = 0, po = 0, pq = false;
      DR[0] = 6, DR[1] = 66, DR[2] = 164, DR[3] = 88, DZ = 90;
      for (int k = 0; k < 64; k++) ce(k, false);
    } else if (!strcmp(w, "end")) break;
  }
  for (int y = OY; y < OY + 222; y++) fwrite(fb[y], 2, 320, stdout);
}
static void newset_mode(char **a) {
  seed = (uint32_t)strtoul(a[0], 0, 0);
  uint64_t b = strtoull(a[1], 0, 16);
  for (int k = 0; k < 64; k++) B[k] = (uint8_t)(b >> k & 1);
  newset();
  printf("%d %d %d %d %d %d\n", PS[0], PCOL[0], PS[1], PCOL[1], PS[2], PCOL[2]);
}

int main(int argc, char **argv) {
  if (argc > 1 && !strcmp(argv[1], "screen")) return screen_mode(), 0;
  if (argc > 3 && !strcmp(argv[1], "newset")) return newset_mode(argv + 2), 0;
  runs();
  host_init();
  shapes();
  scoring();
  newsets();
  if (fails) printf("%d FAILED\n", fails);
  else printf("Block Blast: all tests passed\n");
  return fails != 0;
}

/* Snake on a computer, with the sanitizers (make test):
 *
 *   - the rules on the game's own board: it moves a cell a step, never straight back, two turns kept ahead;
 *     fruit makes it one longer and scores, and another comes; a wall or its own body ends it (not the tail
 *     that moves away); the options: 1, 3 or 5 fruits, the three sizes and speeds, and the modes (Wall adds a
 *     wall a fruit, Portal goes through, Borderless and Peaceful wrap, Peaceful never dies, Twin turns round,
 *     Statue leaves stone, Cheese leaves holes, Yin Yang mirrors, Winged and Magnet move the fruit), and a
 *     long snake that crosses itself in Peaceful keeps its body and its count of cells right;
 *   - the save: the options and the best scores come back; a save damaged, cut, longer or of another version
 *     loads as a sane one (or the defaults);
 *   - the app: a game played to its end (the first fruit eaten, then the wall) keeps its best; the options
 *     changed in the menu are kept; its speed in steps a second for each speed; 300 runs of 3000 frames with
 *     random keys (a fresh RAM each, the save kept between them and sometimes damaged), the screen checked;
 *   - frame pacing: every frame sleeps once, none waits busy. */
#include "host.h"
#define main game_main
#include "../src/main.c"
#undef main

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

#define K(k) (1ull << (k))
static int head(int k) { return S[k].body[S[k].hd]; }
static int hx(int k) { return head(k) & 255; }
static int hy(int k) { return head(k) >> 8; }

/* the save sane: what the game may keep (its options in range, bests up to a full board) */
static bool v_sane(void) {
  for (int i = 0; i < NOPT; i++)
    if (V.opt[i] >= OPT_N[i]) return false;
  for (int i = 0; i < NBEST; i++)
    if (V.best[i] > MAXN && i / 27 != M_PEACEFUL) return false;
  return true;
}

/* ---------------------------------------------------------------- the app (first: fresh RAM in each run) */
static uint64_t keys_none(uint32_t f) { return 0; }
/* OK twice (the title, then Ready): the snake runs right into the first fruit, then the wall */
static uint64_t keys_play(uint32_t f) {
  if (state == S_PLAY && hs->user[0] == 0) hs->user[0] = f; /* when it starts... */
  if (state == S_DIE && hs->user[1] == 0) hs->user[1] = f;  /* ...and when it ends */
  hs->user[2] = (uint32_t)score > hs->user[2] ? (uint32_t)score : hs->user[2];
  hs->user[3] = (uint32_t)nstep;
  return (f >= 5 && f < 8) || (f >= 12 && f < 15) ? K(eadk_key_ok) : 0;
}
static void check_v(void) {
  if (!v_sane()) host_problem("the options or bests are not sane after loading");
}
/* the settings: down (Settings), OK; right on Fruit, down, right twice on Mode (Wall... Portal); Back */
static uint64_t keys_settings(uint32_t f) {
  static const int seq[] = {eadk_key_down, eadk_key_ok, eadk_key_right, eadk_key_down, eadk_key_right, eadk_key_right,
                            eadk_key_back};
  int i = (int)f / 6 - 1;
  return i >= 0 && i < 7 && f % 6 < 2 ? K(seq[i]) : 0;
}
static void check_settings(void) {
  if (V.opt[O_FRUIT] != 1 || V.opt[O_MODE] != M_PORTAL) host_problem("options %d %d", V.opt[O_FRUIT], V.opt[O_MODE]);
  hs->user[5] = state;
}
static void put_save(const void *d, uint32_t len) {
  memset(host_fs, 0, sizeof host_fs);
  ef_write(SAVE_NAME, d, len);
  memcpy(hs->disk, host_fs, sizeof host_fs);
}
static const int keyset[] = {eadk_key_left, eadk_key_right, eadk_key_up, eadk_key_down, eadk_key_left, eadk_key_right,
                             eadk_key_up, eadk_key_down, eadk_key_four, eadk_key_six, eadk_key_two, eadk_key_eight,
                             eadk_key_ok, eadk_key_ok, eadk_key_exe, eadk_key_back};
static void after_random(void) {
  uint32_t n = 0;
  const uint8_t *d = ef_read(SAVE_NAME, &n);
  if (d && (n != sizeof V || d[0] != 'S' || d[1] != 2)) host_problem("a save of %u bytes, %c %d", n, d[0], d[1]);
  if (!v_sane()) host_problem("the options or bests are not sane");
  if ((uint32_t)score > hs->user[0]) hs->user[0] = (uint32_t)score;
}
static void app(void) {
  host_init();
  /* idle on the title: every frame sleeps once */
  memset(hs->disk, 0, sizeof hs->disk);
  CHECK(host_run(600, keys_none, 3, check_v), "idle: %s", hs->msg);
  CHECK(hs->nosleep == 0 && hs->multisleep == 0 && hs->sleeps >= 600 && hs->slept == 13 * hs->sleeps,
        "idle: %u frames, %u sleeps of %u ms in all", hs->frames, hs->sleeps, hs->slept);
  /* a game: the first fruit, then the wall; its best kept */
  for (int speed = 0; speed < 3; speed++) {
    typeof(V) v = {'S', 2, {0}, 0, {0}};
    v.opt[O_SPEED] = (uint8_t)speed;
    put_save(&v, sizeof v);
    CHECK(host_run(400, keys_play, 3, NULL), "a game: %s", hs->msg);
    CHECK(hs->nosleep == 0 && hs->multisleep == 0 && hs->overlong == 0, "a game: %u frames without a sleep", hs->nosleep);
    uint32_t steps = hs->user[3], frames = hs->user[1] - hs->user[0];
    /* 17 x 15: from x = 4 to x = 16 is 12 steps, the 13th crashes */
    CHECK(hs->user[2] == 1 && steps == 12, "speed %d: score %u, %u steps", speed, hs->user[2], steps);
    double ms = frames * 16.0 / 13;
    CHECK(ms > STEP_MS[speed] - 16 && ms < STEP_MS[speed] + 16, "speed %d: %.0f ms a step, not %d", speed, ms,
          STEP_MS[speed]);
    memcpy(host_fs, hs->disk, sizeof host_fs);
    uint32_t n = 0;
    const uint8_t *d = ef_read(SAVE_NAME, &n);
    CHECK(d && n == sizeof V, "no save after a new best");
    if (d && n == sizeof V) {
      memcpy(&v, d, sizeof v);
      int at = ((M_CLASSIC * 3 + 0) * 3 + speed) * 3 + 0;
      CHECK(v.best[at] == 1 && v.opt[O_SPEED] == speed, "best %u at %d", v.best[at], at);
    }
  }
  printf("pacing: %u frames, %u sleeps, %.1f ms asleep a frame (3 ms of work), %u pixels a frame\n", hs->frames,
         hs->sleeps, (double)hs->slept / hs->frames, hs->pixels / hs->frames);
  /* the settings, kept */
  memset(hs->disk, 0, sizeof hs->disk);
  CHECK(host_run(80, keys_settings, 3, check_settings), "settings: %s", hs->msg);
  CHECK(hs->user[5] == S_TITLE, "back on the title");
  CHECK(host_run(10, keys_none, 3, check_settings), "settings again: %s", hs->msg);
  /* saves: damaged, cut, longer, another version; then options out of range and bests too high */
  typeof(V) good = {'S', 2, {3, 5, 2, 1, 2, 7, 3}, 0, {0}};
  for (int i = 0; i < NBEST; i++) good.best[i] = (uint16_t)(i * 7 % 300);
  uint8_t bad[sizeof good + 8];
  uint32_t r = 5;
  for (int t = 0; t < 40; t++) {
    memset(bad, 0x5A, sizeof bad);
    memcpy(bad, &good, sizeof good);
    uint32_t len = sizeof good;
    r = r * 1664525u + 1013904223u;
    if (t < 4) len = t == 0 ? 0 : t == 1 ? 3 : t == 2 ? sizeof good - 1 : sizeof good + 8;
    else if (t == 4) bad[1] = 1;
    else if (t < 20) bad[2 + (r >> 8) % NOPT] = (uint8_t)(r >> 16);
    else for (int k = 0; k < 8; k++) r = r * 1664525u + 1013904223u, bad[(r >> 8) % sizeof good] = (uint8_t)(r >> 20);
    put_save(bad, len);
    CHECK(host_run(20, keys_none, 3, check_v), "save %d: %s", t, hs->msg);
  }
  /* random keys */
  memset(hs->disk, 0, sizeof hs->disk);
  uint32_t frames = 0, quits = 0, best = 0;
  r = 99;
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
    bool ok = host_run(3000, host_random_keys, 1 + r % 6, after_random);
    CHECK(ok, "random run %d: %s", run, hs->msg);
    CHECK(hs->nosleep == 0 && hs->multisleep == 0, "random run %d: %u frames without a sleep", run, hs->nosleep);
    frames += hs->frames, quits += hs->launches - 1, best = hs->user[0] > best ? hs->user[0] : best;
    if (!ok) break;
  }
  printf("random keys: 300 runs, %u frames (left through Quit game and opened again %u times), best score %u\n", frames,
         quits, best);
  memset(host_fs, 0, sizeof host_fs);
}

/* ---------------------------------------------------------------- the rules */
static void setup(int mode, int count, int speed, int size) {
  for (int i = 0; i < NOPT; i++) V.opt[i] = 0;
  V.opt[O_MODE] = (uint8_t)mode, V.opt[O_COUNT] = (uint8_t)count, V.opt[O_SPEED] = (uint8_t)speed;
  V.opt[O_SIZE] = (uint8_t)size;
  now = 100000;
  seed = 12345;
  new_game();
}
static int live_fruit(void) {
  int n = 0;
  for (int i = 0; i < 8; i++) n += ap[i].live && !ap[i].eat;
  return n;
}
/* the board's count of snake cells is the snakes' solid cells (and stone, walls kept apart) */
static bool occ_right(void) {
  static int cnt[MAXN];
  memset(cnt, 0, sizeof cnt);
  for (int k = 0; k < ns; k++)
    for (int i = 0; i < S[k].len; i++) {
      int j = (S[k].tl + i) % MAXN;
      if (solid(&S[k], j)) cnt[at(S[k].body[j])]++;
    }
  for (int c = 0; c < bw * bh; c++)
    if ((occ[c] & O_BODY) != cnt[c]) return false;
  return true;
}
static void clear_fruit(void) {
  for (int i = 0; i < 8; i++) ap[i].live = false;
}
static void fruit_at(int i, int x, int y) { put(i, x | y << 8, 0); }

static void rules(void) {
  /* sizes, speeds, fruit counts */
  for (int size = 0; size < 3; size++)
    for (int count = 0; count < 3; count++) {
      setup(M_CLASSIC, count, size, size);
      CHECK(bw == BW[size] && bh == BH[size] && bw * cs <= 320 && bh * cs <= 240 - HDR, "size %d: %dx%d", size, bw, bh);
      CHECK(live_fruit() == count * 2 + 1, "%d fruits, not %d", live_fruit(), count * 2 + 1);
      CHECK(S[0].len == 4 && hy(0) == bh / 2 && hx(0) == 4 && (S[0].ndir[S[0].hd] & 3) == 0, "the start");
      CHECK(ap[0].p == ((bw - 5) | (bh / 2) << 8), "the first fruit straight ahead");
      CHECK(step_ms() == STEP_MS[size], "speed");
      CHECK(occ_right(), "the board's count");
    }
  /* moving, turning, never straight back, two turns ahead */
  setup(M_CLASSIC, 0, 0, 0);
  clear_fruit();
  fruit_at(0, 0, 0);
  int y0 = hy(0);
  CHECK(step() && hx(0) == 5 && hy(0) == y0 && S[0].len == 4 && score == 0, "a step right");
  ask(2);
  CHECK(S[0].nq == 0, "no turning straight back");
  ask(1), ask(2), ask(3);
  CHECK(S[0].nq == 2 && S[0].q[0] == 1 && S[0].q[1] == 2, "two turns kept: %d", S[0].nq);
  step();
  CHECK(hx(0) == 5 && hy(0) == y0 + 1, "down");
  step();
  CHECK(hx(0) == 4 && hy(0) == y0 + 1 && S[0].nq == 0, "then left");
  CHECK(occ_right(), "the board's count");
  /* fruit: one longer (the step after), a point, another fruit */
  setup(M_CLASSIC, 0, 0, 0);
  for (int i = 0; i < 7; i++) step();
  CHECK(score == 0 && S[0].len == 4, "not there yet");
  step();
  CHECK(score == 1 && hx(0) == bw - 5, "eaten at the 8th step");
  int fruit = live_fruit();
  step();
  CHECK(S[0].len == 5 && fruit == 1 && live_fruit() == 1, "one longer: %d, fruit %d", S[0].len, live_fruit());
  CHECK(occ_right(), "the board's count");
  /* the wall */
  setup(M_CLASSIC, 0, 0, 0);
  ask(3);
  int n = 0;
  while (step() && n < 100) n++;
  CHECK(n == bh / 2, "the wall above, after %d steps (not %d)", n, bh / 2);
  setup(M_CLASSIC, 0, 0, 2);
  n = 0;
  clear_fruit();
  while (step() && n < 100) n++;
  CHECK(n == bw - 5, "the wall on the right, after %d steps", n);
  /* itself: 4 long, round in a square, the tail goes as the head comes; 5 long, it dies */
  for (int len = 4; len <= 5; len++) {
    setup(M_CLASSIC, 0, 0, 0);
    clear_fruit();
    S[0].grow = len - 4;
    for (int i = 0; i < len - 4; i++) step();
    bool alive = true;
    static const int turn[3] = {1, 2, 3};
    for (int i = 0; i < 3 && alive; i++) ask(turn[i]), alive = step();
    CHECK(alive == (len == 4) && S[0].len == len, "%d long, round a square: %s", len, alive ? "alive" : "dead");
  }
  /* Borderless and Peaceful wrap round; Peaceful goes through itself */
  setup(M_BORDERLESS, 0, 0, 0);
  ask(3);
  for (int i = 0; i < bh / 2 + 1; i++) CHECK(step(), "Borderless: no wall");
  CHECK(hy(0) == bh - 1, "out at the bottom: %d", hy(0));
  setup(M_PEACEFUL, 0, 0, 0);
  clear_fruit();
  S[0].grow = 3;
  for (int i = 0; i < 3; i++) step();
  for (int i = 0; i < 40; i++) { /* round a square, through itself */
    ask((i + 1) % 4);
    CHECK(step(), "Peaceful: never dies");
  }
  CHECK(occ_right(), "Peaceful: the board's count");
  /* Wall: a wall for each fruit, and it kills */
  setup(M_WALL, 0, 0, 0);
  for (int i = 0; i < 8; i++) step();
  CHECK(score == 1 && wpop >= 0 && (occ[at(wpop)] & O_WALL), "Wall: a wall after a fruit");
  clear_fruit();
  occ[at((hx(0) + 1) | hy(0) << 8)] |= O_WALL;
  CHECK(!step(), "Wall: a wall kills");
  /* Portal: in one, out of the other, the same way */
  setup(M_PORTAL, 0, 0, 0);
  int other = -1;
  for (int i = 1; i < 8; i++)
    if (ap[i].live && ap[i].kind == ap[0].kind) other = ap[i].p;
  CHECK(ap[0].kind == 1 && other >= 0, "Portal: a pair");
  for (int i = 0; i < 8; i++) step();
  CHECK(score == 1 && S[0].hop == other, "Portal: into it");
  step();
  CHECK(head(0) == other && (S[0].ndir[S[0].hd] & 3) == 0, "Portal: out of the other");
  /* Twin: after a fruit, it turns round (the tail is the head) */
  setup(M_TWIN, 0, 0, 0);
  for (int i = 0; i < 8; i++) step();
  int tail = S[0].body[S[0].tl];
  CHECK(S[0].flip, "Twin: to turn round");
  step();
  CHECK(S[0].body[(S[0].hd + MAXN - 1) % MAXN] == tail && (S[0].ndir[S[0].hd] & 3) == 2, "Twin: going back left");
  CHECK(occ_right(), "Twin: the board's count");
  /* Statue: all but the head turns to stone, and kills */
  setup(M_STATUE, 0, 0, 0);
  for (int i = 0; i < 8; i++) step();
  CHECK(S[0].len == 1 && S[0].grow == 4 && (occ[at((bw - 6) | (bh / 2) << 8)] & O_STONE), "Statue: stone");
  clear_fruit();
  ask(1), step(), ask(2), step(), ask(3);
  CHECK(!step(), "Statue: stone kills");
  /* Cheese: every third cell a hole, which it may cross */
  setup(M_CHEESE, 0, 0, 0);
  clear_fruit();
  S[0].grow = 6;
  int holes = 0;
  for (int i = 0; i < 9; i++) step();
  for (int i = 0; i < S[0].len; i++) holes += !solid(&S[0], (S[0].tl + i) % MAXN);
  CHECK(holes == 3 && occ_right(), "Cheese: %d holes", holes);
  /* Yin Yang: two snakes, the second turns the other way */
  setup(M_YINYANG, 0, 0, 0);
  CHECK(ns == 2 && head(1) == ((bw - 1 - hx(0)) | (bh - 1 - hy(0)) << 8), "Yin Yang: mirrored");
  ask(1);
  step();
  CHECK(hy(0) == bh / 2 - bh / 5 + 1 && hy(1) == bh - 1 - (bh / 2 - bh / 5) - 1, "Yin Yang: one down, one up");
  /* Winged: fruit flies; Magnet: fruit near the head is pulled in */
  setup(M_WINGED, 0, 0, 0);
  int p0 = ap[0].p;
  step(), step();
  CHECK(ap[0].p != p0, "Winged: the fruit flies");
  setup(M_MAGNET, 0, 0, 0);
  for (int i = 0; i < 7; i++) step();
  CHECK(score == 1, "Magnet: pulled in from 2 cells away, a step sooner (score %d)", score);
  /* the board full: no cell for fruit */
  setup(M_CLASSIC, 0, 0, 1);
  clear_fruit();
  for (int c = 0; c < bw * bh; c++) occ[c] |= O_WALL;
  CHECK(pick() < 0 && !spawn(0), "a full board has no room for fruit");
  /* Peaceful: a long snake round a square, crossing itself, fed again and again: its ring of cells and a
     cell's count of it stay right (it stops growing at 4 x 63, a cell's most) */
  setup(M_PEACEFUL, 0, 0, 1);
  clear_fruit();
  for (int i = 0; i < 3000; i++) {
    if (i % 4 == 0) { /* a fruit (out of the way) */
      apple_t a = {0};
      eat(0, &a);
      clear_fruit();
    }
    ask((i + 1) % 4);
    if (!step()) {
      CHECK(0, "Peaceful: died");
      break;
    }
  }
  CHECK(S[0].len < MAXN && S[0].len + S[0].grow <= 4 * O_BODY && score == 750, "Peaceful: %d long (score %d)", S[0].len,
        score);
  CHECK(occ_right(), "Peaceful: a long snake's count of cells");
}

int main(void) {
  host_init();
  app();
  rules();
  printf(fails ? "Snake: FAILED (%d)\n" : "Snake: ok\n", fails);
  return fails != 0;
}

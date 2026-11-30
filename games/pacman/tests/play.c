/* Pac-Man on a computer, with the sanitizers (make test):
 *
 *   - the rules on the game's own maze: 244 dots (4 energizers), 10 and 50 points, a stop for each; walls
 *     stop him, the tunnel takes him round; an energizer turns the ghosts blue (for the level's time) and
 *     round; a blue ghost is eaten for 200, 400, 800, 1600 and goes home as eyes, a ghost that is not blue
 *     kills him (not with No collisions); a death costs a life, the last one ends the game; the last dot
 *     clears the level (the next one, an intermission after level 2); the extra life comes once, at the
 *     option's score; the fruit; the ghosts leave the house by their dot counters; scatter and chase turn
 *     them round;
 *   - the save: the options and the high score come back, and a game left half-way continues with its level,
 *     lives, score and dots; a save damaged, cut, longer or of another version loads sane, and a damaged but
 *     accepted game in progress (any level up to 255, 9 lives, the highest score) plays on;
 *   - 300 runs of 3000 frames of the app with random keys (a fresh RAM each, the save kept between them and
 *     sometimes damaged), through the title, the options, the menus and play, the screen checked;
 *   - frame pacing: every frame of every screen (title, options, menus, play) sleeps once, none waits busy. */
#include "host.h"
#define main game_main
#include "../src/main.c"
#undef main

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)
#define K(k) (1ull << (k))

static int dots_in(const uint8_t *bits) {
  int n = 0;
  for (int i = 0; i < 244; i++) n += bits[i >> 3] >> (i & 7) & 1;
  return n;
}
static bool s_sane(void) { /* what load() leaves */
  if (S.magic != 'P' || S.version != 1 || S.speed > 2 || S.lives > 3 || S.buffer > 4 || S.start < 1 || S.start > 21 ||
      S.bonus > 3 || S.cheat > 1 || S.best > MAX_SCORE)
    return false;
  return !S.has || (S.has == 1 && S.level && S.glives && S.glives <= 9 && S.flags <= 3 && S.score <= MAX_SCORE &&
                    dots_in(S.dots));
}

/* ---------------------------------------------------------------- the app (first: fresh RAM in each run) */
static uint64_t keys_none(uint32_t f) { return 0; }
/* OK (Play), then left and up now and then: a game, left with Home half-way */
static uint64_t keys_game(uint32_t f) {
  if (scene == game_scene && phase == PH_PLAY) hs->user[4]++;
  if (f >= 5 && f < 8) return K(eadk_key_ok);
  return f % 120 < 60 ? K(eadk_key_left) : K(eadk_key_up);
}
static void after_game(void) {
  hs->user[0] = S.has, hs->user[1] = S.level, hs->user[2] = S.glives, hs->user[3] = S.score;
  hs->user[5] = (uint32_t)dots_in(S.dots);
  if (!s_sane()) host_problem("the save is not sane");
}
/* OK on CONTINUE (chosen at once): what the game starts with */
static uint64_t keys_continue(uint32_t f) {
  if (scene == game_scene && !hs->user[6]) {
    hs->user[6] = 1, hs->user[1] = level, hs->user[2] = lives, hs->user[3] = score, hs->user[5] = dots_left;
    hs->user[0] = S.has; /* (the game is no longer one to continue while it is played) */
  }
  return f >= 5 && f < 8 ? K(eadk_key_ok) : 0;
}
/* every screen: the options (three changed), back, a game, its pause menu, Quit game? No, then Resume */
static uint64_t keys_screens(uint32_t f) {
  static const int seq[] = {eadk_key_down, eadk_key_ok,   eadk_key_right, eadk_key_down, eadk_key_right, eadk_key_down,
                            eadk_key_left, eadk_key_back, eadk_key_up,    eadk_key_ok,   eadk_key_back,  eadk_key_down,
                            eadk_key_down, eadk_key_ok,   eadk_key_ok,    eadk_key_up,   eadk_key_up,    eadk_key_ok};
  if (scene == game_scene && !paused && f > 400) hs->user[7]++; /* (playing again after Resume) */
  int i = (int)f / 30 - 1;
  return i >= 0 && i < (int)(sizeof seq / sizeof seq[0]) && f % 30 < 3 ? K(seq[i]) : 0;
}
static void after_screens(void) {
  if (S.speed != 2 || S.lives != 3 || S.buffer != 1) host_problem("options %d %d %d", S.speed, S.lives, S.buffer);
  if (!s_sane()) host_problem("the save is not sane");
}
static void put_save(const void *d, uint32_t len) {
  memset(host_fs, 0, sizeof host_fs);
  ef_write(SAVE_NAME, d, len);
  memcpy(hs->disk, host_fs, sizeof host_fs);
}
static const int keyset[] = {eadk_key_left, eadk_key_right, eadk_key_up, eadk_key_down, eadk_key_left, eadk_key_right,
                             eadk_key_up, eadk_key_down, eadk_key_four, eadk_key_six, eadk_key_two, eadk_key_eight,
                             eadk_key_left, eadk_key_right, eadk_key_up, eadk_key_down, eadk_key_ok, eadk_key_ok,
                             eadk_key_exe, eadk_key_back};
static void after_random(void) {
  if (!s_sane()) host_problem("the save is not sane");
  if (score > hs->user[0]) hs->user[0] = score;
  if (level > hs->user[1]) hs->user[1] = level;
}
static uint64_t keys_continue_then_random(uint32_t f) {
  uint64_t k = host_random_keys(f);
  if (scene == game_scene && level > hs->user[1]) hs->user[1] = level; /* (the level it plays) */
  return f < 20 ? (f >= 5 && f < 8 ? K(eadk_key_ok) : 0) : k;
}
static uint32_t pacing_frames;
static void pacing(const char *what) {
  CHECK(hs->nosleep == 0 && hs->multisleep == 0 && hs->overlong == 0 && hs->slept == 13 * hs->sleeps,
        "%s: %u frames, %u without a sleep, %u with more, %u sleeps of %u ms in all", what, hs->frames, hs->nosleep,
        hs->multisleep, hs->sleeps, hs->slept);
  pacing_frames += hs->frames;
}
static void app(void) {
  host_init();
  memset(hs->disk, 0, sizeof hs->disk);
  CHECK(host_run(600, keys_none, 3, NULL), "idle: %s", hs->msg);
  pacing("the title");
  /* a game, left half-way, then continued */
  CHECK(host_run(1500, keys_game, 3, after_game), "a game: %s", hs->msg);
  pacing("a game");
  CHECK(hs->user[4] > 600, "played %u frames", hs->user[4]);
  uint32_t kept[6];
  memcpy(kept, hs->user, sizeof kept);
  CHECK(kept[0] == 1 && kept[1] == 1 && kept[2] >= 1 && kept[3] > 0 && kept[5] < 244 && kept[5] > 0,
        "the game kept: has %u level %u lives %u score %u dots %u", kept[0], kept[1], kept[2], kept[3], kept[5]);
  CHECK(host_run(60, keys_continue, 3, NULL), "continue: %s", hs->msg);
  pacing("continue");
  CHECK(hs->user[6] && hs->user[1] == kept[1] && hs->user[2] == kept[2] && hs->user[3] == kept[3] &&
        hs->user[5] == kept[5], "continued: level %u lives %u score %u dots %u", hs->user[1], hs->user[2], hs->user[3],
        hs->user[5]);
  /* every screen, and the options kept */
  memset(hs->disk, 0, sizeof hs->disk);
  CHECK(host_run(700, keys_screens, 3, after_screens), "screens: %s", hs->msg);
  pacing("the options and menus");
  CHECK(hs->user[7] > 100, "resumed: %u frames", hs->user[7]);
  printf("pacing: %u frames on every screen, each one sleep (13 ms with 3 ms of work)\n", pacing_frames);
  /* damaged saves that are still accepted: a game at any level, with up to 9 lives, plays on */
  uint32_t r = 3;
  for (int t = 0; t < 24; t++) {
    typeof(S) s;
    memset(&s, 0, sizeof s);
    r = r * 1664525u + 1013904223u;
    s.magic = 'P', s.version = 1, s.speed = (uint8_t)(r % 3), s.lives = (uint8_t)(r >> 4 & 3), s.buffer = (uint8_t)(r >> 6) % 5;
    s.start = (uint8_t)(1 + (r >> 9) % 21), s.bonus = (uint8_t)(r >> 14 & 3), s.cheat = (uint8_t)(r >> 16 & 1);
    s.best = (r >> 3) % (MAX_SCORE + 1), s.has = 1, s.level = (uint8_t)(t < 8 ? 255 - t : 1 + (int)((r >> 17) % 255));
    s.glives = (uint8_t)(1 + (r >> 11) % 9), s.flags = (uint8_t)(r >> 20 & 3), s.score = t & 1 ? (uint32_t)MAX_SCORE - 5 : r % 10000;
    for (int i = 0; i < 32; i++) r = r * 1664525u + 1013904223u, s.dots[i] = (uint8_t)(r >> 24 | (t % 3 ? 0 : 0xFF));
    s.dots[t % 31] |= 1;
    put_save(&s, sizeof s);
    host_random_setup((uint32_t)t + 777, keyset, (int)(sizeof keyset / sizeof keyset[0]));
    CHECK(host_run(1500, keys_continue_then_random, 3, after_random), "accepted save %d (level %d): %s", t, s.level, hs->msg);
    CHECK(hs->user[1] >= s.level, "accepted save %d: continued at level %u, not %d", t, hs->user[1], s.level);
  }
  /* random keys */
  memset(hs->disk, 0, sizeof hs->disk);
  uint32_t frames = 0, quits = 0, best = 0, top = 0;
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
    frames += hs->frames, quits += hs->launches - 1;
    best = hs->user[0] > best ? hs->user[0] : best, top = hs->user[1] > top ? hs->user[1] : top;
    if (!ok) break;
  }
  printf("random keys: 300 runs, %u frames (left through Quit game and opened again %u times), best score %u, level %u\n",
         frames, quits, best, top);
  memset(host_fs, 0, sizeof host_fs);
}

/* ---------------------------------------------------------------- the rules */
static void new_at(int lv) { /* a level from its start, playing */
  S.speed = 1, S.lives = 2, S.buffer = 2, S.start = 1, S.bonus = 0, S.cheat = 0, S.best = 0;
  level = (uint8_t)lv, lives = 3, score = 0, extra = 0, cheat = 0, combo = 0;
  new_level();
  phase = PH_PLAY, phase_t = 0;
}
static int tx_of(int x) { return tile(x); }
/* Pac-Man moves until the score changes (or n pixels) */
static int walk(int n) {
  uint32_t s0 = score;
  int i = 0;
  while (i < n && score == s0) pac_px(), i++;
  return i;
}
static void place(int tx, int ty, int dir) {
  P.x = (int16_t)(tx * 7 + 3), P.y = (int16_t)(ty * 7 + 3), P.dir = (uint8_t)dir, P.want = NONE, P.stall = 0;
}
static void rules(void) {
  /* the maze's dots */
  new_at(1);
  int dots = 0, energizers = 0;
  for (int ty = 0; ty < 31; ty++)
    for (int tx = 0; tx < 28; tx++) dots += cell[ty][tx] == 1, energizers += cell[ty][tx] == 2;
  CHECK(dots_left == 244 && dots == 240 && energizers == 4, "%d dots, %d energizers", dots, energizers);
  CHECK(cell[23][1] == 2 && cell[3][26] == 2 && !cell[23][13] && !cell[23][14], "where they are");
  /* a dot: 10 points, one less, a stop */
  CHECK(P.x == 97 && tx_of(P.y) == 23 && P.dir == LEFT, "the start");
  walk(30);
  CHECK(score == 10 && dots_left == 243 && P.stall == 1 && !cell[23][12], "a dot: score %u, %d left", score, dots_left);
  /* walls: against one, he stays; the tunnel takes him round */
  new_at(1);
  place(1, 23, LEFT);
  int16_t x0 = P.x;
  for (int i = 0; i < 10; i++) pac_px();
  CHECK(P.x == x0 && P.y == 23 * 7 + 3, "against the wall: %d %d", P.x, P.y);
  place(1, 14, LEFT);
  bool wrapped = false;
  for (int i = 0; i < 60; i++) {
    pac_px();
    CHECK(P.x >= -14 && P.x < 210 && P.y == 14 * 7 + 3, "in the tunnel: %d %d", P.x, P.y);
    wrapped |= P.x > 150;
  }
  CHECK(wrapped, "the tunnel takes him round");
  /* an energizer: 50 points, the ghosts blue for 6 s on level 1 (and turned round) */
  new_at(1);
  G[1].st = G_OUT;
  place(2, 23, LEFT);
  cell[23][2] = 0;
  walk(20);
  CHECK(score == 50 && P.stall == 3 && fright_t == 6 * 60, "an energizer: score %u stall %d fright %d", score, P.stall,
        fright_t);
  CHECK(G[0].fright && G[0].rev && G[1].fright && G[1].rev && G[2].fright && !G[2].rev, "blue, turned round");
  new_at(17);
  place(2, 23, LEFT);
  cell[23][2] = 0;
  walk(20);
  CHECK(fright_t == 0 && !G[0].fright && G[0].rev, "level 17: no blue time, only a turn");
  /* blue ghosts eaten: 200, 400, 800, 1600, eyes, a pause */
  new_at(1);
  place(6, 23, LEFT);
  frighten();
  P.stall = 200;
  for (int i = 0; i < 4; i++) {
    G[i].st = G_OUT, G[i].fright = 1, G[i].x = P.x, G[i].y = P.y, G[i].acc = 0;
    uint32_t s0 = score;
    phase = PH_PLAY;
    play_tick();
    CHECK(score - s0 == 200u << i && G[i].st == G_EYES && phase == PH_EAT && eaten_g == i, "ghost %d: %u points", i,
          score - s0);
  }
  for (int i = 0; i < 60; i++) step();
  CHECK(phase == PH_PLAY, "the pause after a ghost");
  /* a ghost that is not blue: a life; the last one ends the game */
  new_at(1);
  lives = 2;
  place(6, 23, LEFT);
  P.stall = 200;
  G[0].x = P.x, G[0].y = P.y, G[0].fright = 0;
  play_tick();
  CHECK(phase == PH_DIE, "caught");
  for (int i = 0; i < 190; i++) step();
  CHECK(phase == PH_READY && lives == 1 && P.x == 97 && G[0].x == 97 && G[0].y == OUT_Y && dots_left == 244,
        "a life less: phase %d lives %d", phase, lives);
  phase = PH_PLAY;
  P.stall = 200;
  G[0].x = P.x, G[0].y = P.y;
  play_tick();
  for (int i = 0; i < 190; i++) step();
  CHECK(phase == PH_OVER && lives == 0, "game over: phase %d lives %d", phase, lives);
  int t = 0;
  while (!step() && t < 1000) t++;
  CHECK(t == 239, "the game over screen, %d ticks", t);
  /* No collisions */
  new_at(1);
  cheat = 1;
  place(6, 23, LEFT);
  P.stall = 200;
  G[0].x = P.x, G[0].y = P.y;
  play_tick();
  CHECK(phase == PH_PLAY, "No collisions: not caught");
  add_score(5000);
  CHECK(S.best == 0, "No collisions: no high score");
  /* the last dot clears the level: the next one, after an intermission after level 2 */
  for (int lv = 1; lv <= 3; lv++) {
    new_at(lv);
    for (int ty = 0; ty < 31; ty++)
      for (int tx = 0; tx < 28; tx++) cell[ty][tx] = 0;
    cell[23][12] = 1, dots_left = 1;
    place(13, 23, LEFT);
    walk(30);
    CHECK(phase == PH_CLEAR && !dots_left, "level %d cleared", lv);
    for (int i = 0; i < 60 + 8 * 12; i++) step();
    CHECK(level == lv + 1 && dots_left == 244 && phase == (lv == 2 ? PH_CUT : PH_READY), "level %d: then %d, phase %d",
          lv, level, phase);
  }
  new_at(255);
  phase = PH_CLEAR, phase_t = 0, dots_left = 0;
  for (int i = 0; i < 60 + 8 * 12; i++) step();
  CHECK(level == 255 && dots_left == 244, "after level 255, 255 again");
  /* the extra life, once, at the option's score */
  for (int b = 0; b < 4; b++) {
    new_at(1);
    S.bonus = (uint8_t)b, score = 9990;
    add_score(10);
    add_score(10000);
    add_score(10000);
    CHECK(lives == 3 + (b < 3) && extra == (b < 3), "bonus %d: lives %d", b, lives);
  }
  new_at(1);
  score = MAX_SCORE - 3;
  add_score(1600);
  CHECK(score == MAX_SCORE && S.best == MAX_SCORE, "the score stops at 9999999");
  /* the fruit: after 70 dots, worth its level's points where it sits */
  new_at(1);
  dots_left = 244 - 69;
  cell[23][12] = 1;
  place(13, 23, LEFT);
  walk(30);
  CHECK(fruit_t >= 560 && fruit_t < 600, "the fruit after 70 dots: %d", fruit_t);
  P.x = 97, P.y = 17 * 7 + 3, P.stall = 200;
  uint32_t s0 = score;
  play_tick();
  CHECK(score - s0 == 100 && !fruit_t && pop_t, "the cherry: %u", score - s0);
  /* the ghost house: Pinky at once, Inky after 30 dots, Clyde after 60 on level 1 */
  new_at(1);
  place(13, 23, LEFT);
  P.stall = 200;
  play_tick();
  CHECK(G[1].st == G_LEAVE && G[2].st == G_HOUSE && G[3].st == G_HOUSE, "Pinky leaves at once");
  G[2].dots = 29, idle_t = 0;
  play_tick();
  CHECK(G[2].st == G_HOUSE, "Inky waits for 30 dots");
  G[2].dots = 30;
  play_tick();
  CHECK(G[2].st == G_LEAVE && G[3].st == G_HOUSE, "Inky leaves after 30");
  for (int i = 0; i < 240 && G[3].st == G_HOUSE; i++) G[3].dots = 0, P.stall = 200, play_tick();
  CHECK(G[3].st == G_LEAVE, "Clyde leaves when no dot is eaten for 4 seconds");
  /* scatter, then chase: the ghosts out turn round */
  new_at(1);
  P.stall = 200;
  wave_t = 419, G[0].rev = 0;
  play_tick();
  CHECK(wave == 1 && G[0].rev, "chase after 7 s of scatter");
  /* a long game of ticks with a player that turns at random, no collisions: nothing leaves the maze */
  new_at(1);
  cheat = 1;
  uint32_t r = 1;
  for (int i = 0; i < 200000; i++) {
    r = r * 1664525u + 1013904223u;
    if (r % 30 == 0) P.want = (uint8_t)(r >> 8 & 3);
    phase = phase == PH_OVER ? PH_PLAY : phase;
    step();
    if (P.x < -14 || P.x >= 210 || P.y < 3 || P.y > 30 * 7) {
      CHECK(0, "Pac-Man out of the maze at %d %d", P.x, P.y);
      break;
    }
    for (int k = 0; k < 4; k++)
      if (G[k].x < -14 || G[k].x >= 210 || G[k].y < 3 || G[k].y > 30 * 7) {
        CHECK(0, "ghost %d out of the maze at %d %d", k, G[k].x, G[k].y);
        i = 1 << 30;
        break;
      }
  }
  printf("a long run: level %d, score %u\n", level, score);
}

/* ---------------------------------------------------------------- the save */
static void saves(void) {
  memset(host_fs, 0, sizeof host_fs);
  load();
  CHECK(s_sane() && S.speed == 1 && S.lives == 2 && S.buffer == 2 && S.start == 1 && !S.has, "no save: the defaults");
  /* options, the high score and a game: back as they were */
  S.speed = 2, S.lives = 3, S.buffer = 4, S.start = 21, S.bonus = 3, S.cheat = 1, S.best = 123450;
  new_at(7);
  S.speed = 2, S.lives = 3, S.buffer = 4, S.start = 21, S.bonus = 3, S.cheat = 1, S.best = 123450;
  lives = 4, score = 98760, extra = 1;
  cell[23][12] = 0, cell[1][1] = 0, dots_left -= 2;
  keep_game();
  save();
  typeof(S) was = S;
  memset(&S, 0, sizeof S);
  load();
  CHECK(!memcmp(&S, &was, sizeof S), "the save should come back as written");
  CHECK(S.has && S.level == 7 && S.glives == 4 && S.score == 98760 && S.flags == 1 && dots_in(S.dots) == 242,
        "the game kept: level %d lives %d dots %d", S.level, S.glives, dots_in(S.dots));
  /* a cleared level is kept as the next one, with all its dots; a lost game is not kept */
  new_at(4);
  dots_left = 0;
  phase = PH_CLEAR;
  keep_game();
  CHECK(S.has && S.level == 5 && dots_in(S.dots) == 244, "cleared: the next level");
  phase = PH_OVER;
  keep_game();
  CHECK(!S.has, "over: nothing to continue");
  new_at(4);
  lives = 1, phase = PH_DIE;
  keep_game();
  CHECK(!S.has, "the last life lost: nothing to continue");
  /* damaged: every bit; cut; longer; another version */
  new_at(3);
  keep_game();
  S.best = 5000;
  memset(&saved, 0, sizeof saved);
  save();
  uint32_t len = 0;
  const uint8_t *d = ef_read(SAVE_NAME, &len);
  uint8_t good[sizeof S];
  CHECK(d && len == sizeof S, "saved %u bytes", len);
  memcpy(good, d, sizeof good);
  for (unsigned i = 0; i < sizeof good; i++)
    for (int b = 0; b < 8; b++) {
      uint8_t bad[sizeof good];
      memcpy(bad, good, sizeof bad);
      bad[i] ^= (uint8_t)(1 << b);
      ef_write(SAVE_NAME, bad, sizeof bad);
      load();
      CHECK(s_sane(), "byte %u bit %d damaged: not sane", i, b);
    }
  static const uint32_t cuts[] = {0, 1, 4, sizeof good - 1, sizeof good + 3};
  for (unsigned c = 0; c < sizeof cuts / sizeof cuts[0]; c++) {
    uint8_t b2[sizeof good + 3];
    memset(b2, 0xEE, sizeof b2);
    memcpy(b2, good, cuts[c] < sizeof good ? cuts[c] : sizeof good);
    ef_write(SAVE_NAME, b2, cuts[c]);
    memset(&S, 0xEE, sizeof S);
    load();
    CHECK(s_sane() && S.speed == 1 && !S.has && !S.best, "a save of %u bytes: the defaults", cuts[c]);
  }
  good[1] = 2;
  ef_write(SAVE_NAME, good, sizeof good);
  load();
  CHECK(s_sane() && !S.has && !S.best, "another version: the defaults");
  uint32_t r = 11;
  for (int t = 0; t < 3000; t++) {
    uint8_t g[sizeof good];
    for (unsigned i = 0; i < sizeof g; i++) r = r * 1103515245u + 12345u, g[i] = (uint8_t)(r >> 16);
    g[0] = 'P', g[1] = 1;
    if (t & 1) g[12] = 1, g[13] = (uint8_t)(r >> 3), g[14] = (uint8_t)(r % 10), g[15] = (uint8_t)(r % 4);
    ef_write(SAVE_NAME, g, sizeof g);
    load();
    CHECK(s_sane(), "garbage %d: not sane", t);
  }
  memset(host_fs, 0, sizeof host_fs);
}

int main(void) {
  host_init();
  app();
  build_walls();
  rules();
  saves();
  printf(fails ? "Pac-Man: FAILED (%d)\n" : "Pac-Man: ok\n", fails);
  return fails != 0;
}

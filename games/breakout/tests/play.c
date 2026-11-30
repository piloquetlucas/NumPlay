/* Block Breaker on a computer, with the sanitizers (make test):
 *
 *   - the rules on the game's own field: the ball waits on the paddle until OK, bounces off the sides and the
 *     top, off the paddle (to the left on its left half, to the right on its right half, never too flat), off
 *     a brick which breaks (10 points, 50 with a power-up; a fireball goes through); TNT breaks the bricks
 *     around; the power-ups (a life, up to 5; three balls; a wider paddle; a fireball; a laser whose shots
 *     break bricks); a ball lost costs a life, the last one ends the game and keeps the best; the last brick
 *     clears the wall (100 x its number) and the next one comes, a little faster; a ball that never meets the
 *     paddle is turned now and then so it can't loop forever;
 *   - the save: the walls reached, the speed and shake settings and the best score come back, and a save
 *     damaged, cut, longer or of another version loads as the defaults (or a sane one);
 *   - the app: a game lost to its end keeps its best; the settings changed are kept; the start wall can be
 *     chosen among those reached; 300 runs of 3000 frames with random keys (a fresh RAM each, the save kept
 *     between them and sometimes damaged), the screen checked;
 *   - frame pacing: every frame sleeps once (to 60 frames a second), none waits busy. */
#include "host.h"
#define main game_main
#include "../src/main.c"
#undef main

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)
#define K(k) (1ull << (k))

static bool sv_sane(void) {
  return sv.magic == 'B' && sv.version == 2 && sv.reached >= 1 && sv.reached <= 99 && sv.speed < 3 && sv.shake < 2 &&
         sv.best <= 99999;
}

/* ---------------------------------------------------------------- the app (first: fresh RAM in each run) */
static uint64_t keys_none(uint32_t f) { return 0; }
/* OK (Play), OK (serve), then nothing: the balls are lost, three times, and the game is over */
static uint64_t keys_lose(uint32_t f) {
  if (hs->user[0]) return 0; /* (over: no new game) */
  if (state == S_OVER) hs->user[0] = f, hs->user[1] = (uint32_t)score;
  if (state == S_LOST && f > hs->user[2] + 1) hs->user[3]++; /* (a ball lost) */
  if (state == S_LOST) hs->user[2] = f;
  return f % 40 >= 5 && f % 40 < 8 ? K(eadk_key_ok) : 0;
}
static void after_lose(void) {
  if (!sv_sane()) host_problem("the save is not sane");
  hs->user[4] = sv.best;
}
/* the settings: down (Settings), OK, OK (speed), down, OK (shake), Back; then right (a start wall) */
static uint64_t keys_settings(uint32_t f) {
  static const int seq[] = {eadk_key_down, eadk_key_ok, eadk_key_ok, eadk_key_down, eadk_key_ok, eadk_key_back,
                            eadk_key_up, eadk_key_right, eadk_key_right};
  int i = (int)f / 10 - 1;
  return i >= 0 && i < 9 && f % 10 < 2 ? K(seq[i]) : 0;
}
static void after_settings(void) {
  hs->user[0] = sv.speed, hs->user[1] = sv.shake, hs->user[2] = (uint32_t)start_lv, hs->user[3] = (uint32_t)state;
}
static void put_save(const void *d, uint32_t len) {
  memset(host_fs, 0, sizeof host_fs);
  ef_write(SAVE_NAME, d, len);
  memcpy(hs->disk, host_fs, sizeof host_fs);
}
static void check_load(void) {
  hs->user[0] = sv.reached, hs->user[1] = sv.speed, hs->user[2] = sv.shake, hs->user[3] = sv.best;
  if (!sv_sane()) host_problem("not sane after loading");
}
static const int keyset[] = {eadk_key_left, eadk_key_right, eadk_key_up, eadk_key_down, eadk_key_left, eadk_key_right,
                             eadk_key_four, eadk_key_six, eadk_key_left, eadk_key_right, eadk_key_ok, eadk_key_ok,
                             eadk_key_exe, eadk_key_back};
static void after_random(void) {
  if (!sv_sane()) host_problem("the save is not sane");
  if ((uint32_t)score > hs->user[0]) hs->user[0] = (uint32_t)score;
  if ((uint32_t)level > hs->user[1]) hs->user[1] = (uint32_t)level;
}
static void app(void) {
  host_init();
  memset(hs->disk, 0, sizeof hs->disk);
  CHECK(host_run(600, keys_none, 3, NULL), "idle: %s", hs->msg);
  CHECK(hs->nosleep == 0 && hs->multisleep == 0 && hs->overlong == 0 && hs->sleeps >= 600 &&
        hs->slept > 13 * hs->sleeps && hs->slept < 14 * hs->sleeps,
        "idle: %u frames, %u sleeps of %u ms in all", hs->frames, hs->sleeps, hs->slept);
  /* a game lost: three balls, game over, the best kept */
  CHECK(host_run(1500, keys_lose, 3, after_lose), "a game: %s", hs->msg);
  CHECK(hs->nosleep == 0 && hs->multisleep == 0 && hs->overlong == 0, "a game: %u frames without a sleep", hs->nosleep);
  printf("pacing: %u frames, %u sleeps, %.2f ms asleep a frame (3 ms of work), %u pixels a frame\n", hs->frames,
         hs->sleeps, (double)hs->slept / hs->frames, hs->pixels / hs->frames);
  CHECK(hs->user[0] && hs->user[3] == 3 && hs->user[4] == hs->user[1], "game over at frame %u, %u balls lost, best %u of %u",
        hs->user[0], hs->user[3], hs->user[4], hs->user[1]);
  /* the settings, and the start wall among those reached */
  typeof(sv) s = {'B', 2, 5, 1, 1, {0}, 1234};
  put_save(&s, sizeof s);
  CHECK(host_run(120, keys_settings, 3, after_settings), "settings: %s", hs->msg);
  CHECK(hs->user[0] == 2 && hs->user[1] == 0 && hs->user[2] == 2 && hs->user[3] == S_TITLE,
        "settings: speed %u shake %u start %u", hs->user[0], hs->user[1], hs->user[2]);
  CHECK(host_run(10, keys_none, 3, check_load), "settings again: %s", hs->msg);
  CHECK(hs->user[0] == 5 && hs->user[1] == 2 && hs->user[2] == 0 && hs->user[3] == 1234, "kept: %u %u %u %u",
        hs->user[0], hs->user[1], hs->user[2], hs->user[3]);
  /* saves damaged, cut, longer, another version */
  uint8_t bad[sizeof s + 4];
  uint32_t r = 5;
  for (int t = 0; t < 30; t++) {
    memset(bad, 0x77, sizeof bad);
    memcpy(bad, &s, sizeof s);
    uint32_t len = sizeof s;
    r = r * 1664525u + 1013904223u;
    if (t < 4) len = t == 0 ? 0 : t == 1 ? 2 : t == 2 ? sizeof s - 1 : sizeof s + 4;
    else if (t == 4) bad[1] = 1;
    else bad[(r >> 8) % sizeof s] = (uint8_t)(r >> 20);
    put_save(bad, len);
    CHECK(host_run(20, keys_none, 3, check_load), "save %d: %s", t, hs->msg);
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
  printf("random keys: 300 runs, %u frames (left through Quit game and opened again %u times), best score %u\n", frames,
         quits, best);
  memset(host_fs, 0, sizeof host_fs);
}

/* ---------------------------------------------------------------- the rules */
static void fresh(int lv) {
  sv.magic = 'B', sv.version = 2, sv.reached = 99, sv.speed = 1, sv.shake = 1, sv.best = 0;
  memcpy(&saved, &sv, sizeof sv);
  start_lv = lv + 1;
  seed = 0x2545F491;
  new_game();
}
static int count_bricks(void) {
  int n = 0;
  for (int r = 0; r < ROWS; r++)
    for (int c = 0; c < COLS; c++) n += brick[r][c] != 0;
  return n;
}
static void clear_bricks(void) {
  for (int r = 0; r < ROWS; r++)
    for (int c = 0; c < COLS; c++) brick[r][c] = 0;
  bricks_left = 0;
}
static void put_ball(ball_t *b, int x, int y, int vx, int vy) { /* in pixels, speeds in 256ths */
  memset(b, 0, sizeof *b);
  b->on = 1, b->x = x * ONE, b->y = y * ONE, b->vx = vx, b->vy = vy;
}
static void rules(void) {
  /* a new game: 3 lives, Google's wall, the ball on the paddle */
  fresh(0);
  CHECK(state == S_READY && lives == 3 && score == 0 && level == 0 && bricks_left == count_bricks() && bricks_left == 28,
        "a new game: state %d, %d bricks", state, bricks_left);
  CHECK(ball[0].on && ball[0].stuck && ball[0].y == (PY - BS) * ONE, "the ball on the paddle");
  for (int i = 0; i < 30; i++) tick(1, false);
  CHECK(state == S_READY && ball[0].stuck && px > W / 2 * ONE && ball[0].x >> 8 == (px >> 8) + ball[0].off - BS / 2,
        "it goes with the paddle");
  tick(0, true);
  CHECK(state == S_PLAY && !ball[0].stuck && ball[0].vy < 0, "OK serves it, up");
  int s0 = spd;
  /* the sides and the top */
  clear_bricks();
  brick[6][6] = 1, bricks_left = 1; /* (one left, out of the way) */
  put_ball(&ball[0], 0, 150, -300, -200);
  ball_tick(&ball[0]);
  CHECK(ball[0].vx > 0 && ball[0].x >= 0, "off the left side");
  put_ball(&ball[0], W - BS, 150, 300, -200);
  ball_tick(&ball[0]);
  CHECK(ball[0].vx < 0 && ball[0].x <= (W - BS) * ONE, "off the right side");
  put_ball(&ball[0], 100, TOP + 1, 100, -400);
  ball_tick(&ball[0]);
  CHECK(ball[0].vy > 0 && ball[0].y >= TOP * ONE, "off the top");
  /* the paddle: left half to the left, right half to the right, never flat */
  for (int side = -1; side <= 1; side += 2) {
    px = 160 * ONE, pw = 60;
    put_ball(&ball[0], 160 - BS / 2 + side * 20, PY - BS - 1, 0, 400);
    ball_tick(&ball[0]);
    CHECK(ball[0].vy < 0 && (side < 0 ? ball[0].vx < 0 : ball[0].vx > 0) && iabs(ball[0].vy) * 256 >= spd * 120,
          "the paddle's %s half: %d %d", side < 0 ? "left" : "right", ball[0].vx, ball[0].vy);
  }
  put_ball(&ball[0], 10, PY - BS - 1, 0, 400); /* missed: lost under the screen */
  px = 250 * ONE;
  for (int i = 0; i < 40 && ball[0].on; i++) ball_tick(&ball[0]);
  CHECK(!ball[0].on, "a ball missed goes");
  /* a brick: it breaks, 10 points, the ball comes back; with a power-up, 50 */
  fresh(0);
  clear_bricks();
  brick[3][3] = 1, brick[6][0] = 1 | U_WIDE << 3, bricks_left = 2;
  state = S_PLAY;
  int bx = brick_x(3) + BW / 2 - BS / 2, by = brick_y(3) + BH + 1;
  put_ball(&ball[0], bx, by, 0, -400);
  for (int i = 0; i < 3 && brick[3][3]; i++) ball_tick(&ball[0]);
  CHECK(!brick[3][3] && bricks_left == 1 && score == 10 && ball[0].vy > 0, "a brick: score %d, vy %d", score, ball[0].vy);
  put_ball(&ball[0], brick_x(0) + 4, brick_y(6) + BH + 1, 0, -400);
  for (int i = 0; i < 3 && brick[6][0]; i++) ball_tick(&ball[0]);
  CHECK(score == 60 && pw_to == 90 && wide_t, "a power-up brick: score %d, the paddle %d", score, pw_to);
  /* a fireball goes through */
  fresh(0);
  clear_bricks();
  brick[3][3] = brick[2][3] = 1, bricks_left = 2;
  state = S_PLAY, fire_t = 100;
  put_ball(&ball[0], brick_x(3) + BW / 2 - BS / 2, brick_y(3) + BH + 1, 0, -400);
  for (int i = 0; i < 20; i++) ball_tick(&ball[0]);
  CHECK(!brick[3][3] && !brick[2][3] && ball[0].vy < 0, "a fireball goes through");
  /* TNT: the bricks around too */
  fresh(0);
  clear_bricks();
  for (int r = 1; r <= 3; r++)
    for (int c = 1; c <= 3; c++) brick[r][c] = 1;
  brick[2][2] = 1 | U_TNT << 3, brick[5][5] = 1, bricks_left = 10;
  break_brick(2, 2);
  CHECK(bricks_left == 1 && brick[5][5] && score == 50 + 8 * 10, "TNT: %d left, score %d", bricks_left, score);
  /* power-ups: a life (up to 5), three balls, a laser */
  fresh(0);
  power_up(U_LIFE, 0, 0), power_up(U_LIFE, 0, 0), power_up(U_LIFE, 0, 0);
  CHECK(lives == 5, "lives up to 5: %d", lives);
  state = S_PLAY;
  launch(&ball[0]);
  power_up(U_MULTI, 0, 0);
  int on = 0;
  for (int i = 0; i < NBALL; i++) on += ball[i].on;
  CHECK(on == 3 && ball[1].vx != ball[2].vx, "three balls: %d", on);
  fresh(0);
  clear_bricks();
  brick[0][2] = 1, brick[6][6] = 1, bricks_left = 2;
  state = S_PLAY;
  launch(&ball[0]);
  put_ball(&ball[0], 300, 100, 0, -10); /* (out of the way) */
  px = (brick_x(2) + 4 + pw / 2 - 4) * ONE;
  power_up(U_LASER, 0, 0);
  for (int i = 0; i < 120 && brick[0][2]; i++) play_tick(0, false), ball[0].x = 300 * ONE, ball[0].y = 100 * ONE;
  CHECK(!brick[0][2], "the laser breaks a brick");
  /* lives: a ball lost, then the last, game over and the best kept */
  fresh(0);
  tick(0, true);
  score = 777;
  for (int lost = 0; lost < 3; lost++) {
    ball[0].y = (H + 1) * ONE, ball[0].vy = 300;
    for (int i = 1; i < NBALL; i++) ball[i].on = 0;
    tick(0, false);
    CHECK(state == S_LOST, "a ball lost: state %d", state);
    for (int i = 0; i < 71; i++) tick(0, false);
    CHECK(lives == 2 - lost && state == (lost < 2 ? S_READY : S_OVER), "after %d lost: %d lives, state %d", lost + 1,
          lives, state);
    if (lost < 2) tick(0, true);
  }
  CHECK(sv.best == 777 && fresh_best, "the best kept: %u", sv.best);
  /* the last brick: the wall cleared, the next one a little faster */
  for (int lv = 0; lv < 20; lv++) {
    fresh(lv);
    int sp = spd0;
    tick(0, true);
    clear_bricks();
    brick[0][0] = 1, bricks_left = 1;
    int32_t sc = score;
    break_brick(0, 0);
    play_tick(0, false);
    CHECK(state == S_CLEAR && score == sc + 10 + 100 * (lv + 1), "wall %d cleared: score %d", lv + 1, score);
    for (int i = 0; i < 101; i++) tick(0, false);
    CHECK(level == lv + 1 && state == S_READY && bricks_left == count_bricks() && bricks_left > 0 && sv.reached == 99,
          "then wall %d", level + 1);
    CHECK(spd0 >= sp && (lv >= 16 || spd0 > sp), "wall %d: speed %d after %d", level + 1, spd0, sp);
  }
  fresh(0);
  sv.reached = 1;
  state = S_CLEAR, st_t = 100;
  tick(0, false);
  CHECK(sv.reached == 2 && level == 1, "the walls reached: %d", sv.reached);
  (void)s0;
  /* a ball that never meets the paddle is turned: no endless loop between the walls */
  fresh(0);
  clear_bricks();
  brick[6][6] = 1, bricks_left = 1;
  state = S_PLAY;
  set_speed(600);
  put_ball(&ball[0], 100, 100, 0, -600); /* straight up and down, between the top and... */
  int xs = 100;
  bool moved = false;
  for (int i = 0; i < 3000 && ball[0].on; i++) {
    tick(0, false);
    if (ball[0].vy > 0 && ball[0].y > 150 * ONE) ball[0].vy = -ball[0].vy; /* ...an imaginary floor */
    moved |= iabs((ball[0].x >> 8) - xs) > 20;
  }
  CHECK(moved, "the ball should be turned after a while");
  /* long games played by a paddle that follows the ball: nothing leaves the field */
  int walls = 0;
  for (int game = 0; game < 20; game++) {
    fresh(game % 12);
    seed = 0x9E3779B9u * (uint32_t)(game + 1);
    for (int t = 0; t < 60 * 120 && state != S_OVER; t++) {
      ball_t *b = &ball[0];
      for (int i = 1; i < NBALL; i++)
        if (ball[i].on && (!b->on || ball[i].y > b->y)) b = &ball[i];
      int dd = (b->x >> 8) + BS / 2 - (px >> 8) + (int)(seed % 21) - 10;
      int lv = level;
      tick(dd > 3 ? 1 : dd < -3 ? -1 : 0, state == S_READY && t % 30 == 0);
      walls += level != lv;
      for (int i = 0; i < NBALL; i++)
        if (ball[i].on && (ball[i].x < 0 || ball[i].x > (W - BS) * ONE || ball[i].y < TOP * ONE)) {
          CHECK(0, "a ball off the field: %d %d", ball[i].x >> 8, ball[i].y >> 8);
          t = 1 << 30;
          break;
        }
      CHECK(bricks_left == count_bricks() || state == S_CLEAR, "bricks %d, counted %d", bricks_left, count_bricks());
      if (bricks_left != count_bricks() && state != S_CLEAR) break;
    }
  }
  printf("a following paddle: 20 games, %d walls cleared\n", walls);
  CHECK(walls > 5, "a following paddle should clear walls");
}

/* ---------------------------------------------------------------- the save */
static void saves(void) {
  memset(host_fs, 0, sizeof host_fs);
  memset(&sv, 0, sizeof sv), memset(&saved, 0, sizeof saved);
  load();
  CHECK(sv_sane() && sv.reached == 1 && sv.speed == 1 && sv.shake == 1 && !sv.best, "no save: the defaults");
  sv.reached = 42, sv.speed = 2, sv.shake = 0, sv.best = 99999;
  save();
  typeof(sv) was = sv;
  memset(&sv, 0, sizeof sv);
  load();
  CHECK(!memcmp(&sv, &was, sizeof sv), "the save should come back");
  uint32_t len = 0;
  const uint8_t *d = ef_read(SAVE_NAME, &len);
  uint8_t good[sizeof sv];
  CHECK(d && len == sizeof sv, "%u bytes", len);
  memcpy(good, d, sizeof good);
  for (unsigned i = 0; i < sizeof good; i++)
    for (int b = 0; b < 8; b++) {
      uint8_t bad[sizeof good];
      memcpy(bad, good, sizeof bad);
      bad[i] ^= (uint8_t)(1 << b);
      ef_write(SAVE_NAME, bad, sizeof bad);
      memset(&sv, 0, sizeof sv);
      load();
      CHECK(sv_sane(), "byte %u bit %d damaged: not sane", i, b);
    }
  for (uint32_t n = 0; n <= sizeof good + 4; n += n == sizeof good - 1 ? 2 : 1) {
    if (n == sizeof good) continue;
    uint8_t b2[sizeof good + 4];
    memset(b2, 'B', sizeof b2);
    memcpy(b2, good, n < sizeof good ? n : sizeof good);
    ef_write(SAVE_NAME, b2, n);
    memset(&sv, 0, sizeof sv);
    load();
    CHECK(sv_sane() && sv.reached == 1 && !sv.best, "a save of %u bytes: the defaults", n);
  }
  memset(host_fs, 0, sizeof host_fs);
}

int main(void) {
  host_init();
  app();
  rules();
  saves();
  printf(fails ? "Block Breaker: FAILED (%d)\n" : "Block Breaker: ok\n", fails);
  return fails != 0;
}

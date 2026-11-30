/* Flappy Bird on a computer, with the sanitizers (make test):
 *
 *   - the rules on the game's own state: a flap sends the bird up at the jump's speed, gravity pulls it
 *     back down to the fall's top speed, never above the screen; the pipes come one space apart, a pipe
 *     passed scores once; the ground, a pipe's cap or shaft kills, the gap does not (nor anything with No
 *     collisions); dead, the bird falls to the ground and the game is over, its best kept (not in practice);
 *     Speed up makes the pipes faster every few points; every gap can be reached from the one before; with
 *     every event on, often and stacked, a long game keeps the gaps a flap wide and the pipes on the screen;
 *   - the save: the mode, the bests and the settings come back; a save damaged, cut, longer or of another
 *     version loads sane (each setting in range, or its default);
 *   - the app: a game played by a bot keeps its best; the settings changed are kept; 300 runs of 3000 frames
 *     with random keys (a fresh RAM each, the save kept between them and sometimes damaged), screen checked;
 *   - frame pacing: every frame sleeps once (15 ms frames), none waits busy. */
#include "host.h"
#define main game_main
#include "../src/main.c"
#undef main

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)
#define K(k) (1ull << (k))

static bool sv_sane(void) {
  if (sv.mode > 1 || sv.best[0] > 9999 || sv.best[1] > 9999) return false;
  for (int i = 0; i < NOPT; i++)
    if (sv.opt[i] >= opt_count[i]) return false;
  return true;
}
/* the next pipe ahead of the bird (or the one it is in), or -1 */
static int next_pipe(void) {
  int best = -1;
  for (int i = 0; i < NP; i++)
    if (P[i].on && (P[i].x >> 8) + LW >= BX - 9 && (best < 0 || P[i].x < P[best].x)) best = i;
  return best;
}
static int next_gap(void) { /* its gap's middle */
  int i = next_pipe();
  return i < 0 ? 100 : (gap_top(&P[i]) + gap_bot(&P[i])) / 2;
}
/* a bot: flaps when it would soon be too low for the next gap, and a flap would not take it into the top pipe */
static bool bot_flaps(void) {
  int i = next_pipe(), gt = i < 0 ? 40 : gap_top(&P[i]), gb = i < 0 ? 160 : gap_bot(&P[i]);
  int32_t y = by, v = vy;
  for (int k = 0; k < 4; k++) v = imin(v + (grav * pull(false) >> 8), maxfall), y += v;
  if ((y >> 8) + 6 < gb - 3) return false;
  int32_t top = by;
  v = -(jump * pull(true) >> 8), y = by;
  for (int k = 0; k < 60 && v < 0; k++) v += grav * pull(false) >> 8, y += v, top = y < top ? y : top;
  return (top >> 8) - 6 > gt + 1 || (by >> 8) - 6 > gb;
}

/* ---------------------------------------------------------------- the app (first: fresh RAM in each run) */
static uint64_t keys_none(uint32_t f) { return 0; }
static uint32_t last_flap;
/* OK (Classic), OK (the first flap), then the bot until 5 points, then nothing */
static uint64_t keys_bot(uint32_t f) {
  if (state == S_OVER && !hs->user[0]) hs->user[0] = f, hs->user[1] = (uint32_t)score;
  if (hs->user[0]) return 0;
  if (f >= 5 && f < 8) return K(eadk_key_ok);
  if (state == S_READY && f % 20 < 2) return K(eadk_key_ok);
  if (state == S_PLAY && score < 5 && bot_flaps() && f > last_flap + 1) {
    last_flap = f;
    return K(eadk_key_ok);
  }
  return 0;
}
static void after_bot(void) {
  hs->user[2] = sv.best[0];
  if (!sv_sane()) host_problem("not sane");
}
/* Settings (down), OK; right on Speed; down x4, right on Moving pipes; Back; Custom (right), OK: a game */
static uint64_t keys_settings(uint32_t f) {
  static const int seq[] = {eadk_key_down, eadk_key_ok, eadk_key_right, eadk_key_down, eadk_key_down, eadk_key_down,
                            eadk_key_down, eadk_key_right, eadk_key_back, eadk_key_up, eadk_key_right, eadk_key_ok};
  int i = (int)f / 12 - 1;
  if (state == S_READY) hs->user[3] = (uint32_t)spd0 | (uint32_t)moving << 16;
  return i >= 0 && i < 12 && f % 12 < 2 ? K(seq[i]) : 0;
}
static void after_settings(void) {
  hs->user[0] = sv.opt[O_SPEED], hs->user[1] = sv.opt[O_MOVING], hs->user[2] = sv.mode;
  if (!sv_sane()) host_problem("not sane");
}
static void put_save(const void *d, uint32_t len) {
  memset(host_fs, 0, sizeof host_fs);
  ef_write(SAVE_NAME, d, len);
  memcpy(hs->disk, host_fs, sizeof host_fs);
}
static void check_load(void) {
  if (!sv_sane()) host_problem("not sane after loading");
  hs->user[0] = sv.best[0], hs->user[1] = sv.best[1], hs->user[2] = sv.opt[O_GAP];
}
static const int keyset[] = {eadk_key_ok, eadk_key_ok, eadk_key_ok, eadk_key_ok, eadk_key_up, eadk_key_exe,
                             eadk_key_five, eadk_key_eight, eadk_key_left, eadk_key_right, eadk_key_up, eadk_key_down,
                             eadk_key_two, eadk_key_four, eadk_key_six, eadk_key_back};
static void after_random(void) {
  if (!sv_sane()) host_problem("not sane");
  if ((uint32_t)score > hs->user[0]) hs->user[0] = (uint32_t)score;
}
static void app(void) {
  host_init();
  memset(hs->disk, 0, sizeof hs->disk);
  CHECK(host_run(600, keys_none, 3, NULL), "idle: %s", hs->msg);
  CHECK(hs->nosleep == 0 && hs->multisleep == 0 && hs->sleeps >= 600 && hs->slept == 12 * hs->sleeps,
        "idle: %u frames, %u sleeps of %u ms in all", hs->frames, hs->sleeps, hs->slept);
  /* a game: 5 points, then down; the best kept */
  CHECK(host_run(3000, keys_bot, 3, after_bot), "a game: %s", hs->msg);
  CHECK(hs->nosleep == 0 && hs->multisleep == 0 && hs->overlong == 0, "a game: %u frames without a sleep", hs->nosleep);
  printf("pacing: %u frames, %u sleeps, %.1f ms asleep a frame (3 ms of work), %u pixels a frame\n", hs->frames,
         hs->sleeps, (double)hs->slept / hs->frames, hs->pixels / hs->frames);
  CHECK(hs->user[0] && hs->user[1] == 5 && hs->user[2] == 5, "game over at frame %u, score %u, best %u", hs->user[0],
        hs->user[1], hs->user[2]);
  /* the settings */
  memset(hs->disk, 0, sizeof hs->disk);
  CHECK(host_run(200, keys_settings, 3, after_settings), "settings: %s", hs->msg);
  CHECK(hs->user[0] == 3 && hs->user[1] == 1 && hs->user[2] == 1 && hs->user[3] == (466u | 1u << 16),
        "settings: speed %u moving %u mode %u, game %x", hs->user[0], hs->user[1], hs->user[2], hs->user[3]);
  CHECK(host_run(10, keys_none, 3, after_settings), "settings again: %s", hs->msg);
  CHECK(hs->user[0] == 3 && hs->user[1] == 1 && hs->user[2] == 1, "kept: %u %u %u", hs->user[0], hs->user[1], hs->user[2]);
  /* saves damaged, cut, longer, another version */
  typeof(sv) s = {'F', 1, 1, 0, {42, 4321}, {0}};
  for (int i = 0; i < NOPT; i++) s.opt[i] = (uint8_t)(opt_count[i] - 1);
  uint8_t bad[sizeof s + 4];
  uint32_t r = 5;
  for (int t = 0; t < 40; t++) {
    memset(bad, 0x77, sizeof bad);
    memcpy(bad, &s, sizeof s);
    uint32_t len = sizeof s;
    r = r * 1664525u + 1013904223u;
    if (t < 4) len = t == 0 ? 0 : t == 1 ? 2 : t == 2 ? sizeof s - 1 : sizeof s + 4;
    else if (t == 4) bad[1] = 2;
    else if (t > 5) bad[(r >> 8) % sizeof s] = (uint8_t)(r >> 20);
    put_save(bad, len);
    CHECK(host_run(20, keys_none, 3, check_load), "save %d: %s", t, hs->msg);
    if (t == 5) CHECK(hs->user[0] == 42 && hs->user[1] == 4321 && hs->user[2] == 2, "the save: %u %u", hs->user[0], hs->user[1]);
    if (t < 5) CHECK(hs->user[0] == 0 && hs->user[1] == 0 && hs->user[2] == opt_default[O_GAP], "save %d: the defaults", t);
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
static void play(int mode) { /* a game from its first flap */
  sv.mode = (uint8_t)mode;
  new_game();
  by = 100 << 8, state = S_PLAY, tick = 0;
  flap();
}
static void rules(void) {
  for (int i = 0; i < NOPT; i++) sv.opt[i] = opt_default[i];
  /* a flap, gravity, the top speed of a fall, the top of the screen */
  play(0);
  CHECK(vy == -870 && grav == 51 && maxfall == 1152, "classic: flap %d, gravity %d, fall %d", vy, grav, maxfall);
  int32_t v = vy, y = by;
  play_step();
  CHECK(vy == v + grav && by == y + vy, "a step: %d %d", vy, by);
  for (int i = 0; i < 200; i++) {
    int32_t was = vy;
    play_step();
    if (state != S_PLAY) break;
    CHECK(vy == (was + grav < maxfall ? was + grav : maxfall), "gravity: %d after %d", vy, was);
  }
  CHECK(state == S_DEAD && (by >> 8) + 6 >= GY, "the ground: state %d, y %d", state, by >> 8);
  play(0);
  for (int i = 0; i < 60; i++) {
    if (i % 3 == 0) flap();
    play_step();
    CHECK(by >= 0, "above the screen: %d", by);
    P[0].on = P[1].on = 0; /* (no pipes) */
  }
  CHECK((by >> 8) <= 1 && state == S_PLAY, "flapping to the top: stays there (y %d)", by >> 8);
  /* the pipes: one space apart; each passed scores once */
  play(0);
  int passed = 0;
  for (int i = 0; i < 2000 && state == S_PLAY; i++) {
    by = next_gap() << 8, vy = 0; /* (held in the gap) */
    int s0 = score;
    play_step();
    passed += score != s0;
    CHECK(score - s0 <= 1, "two points at once");
    for (int a = 0; a < NP; a++)
      for (int b = 0; b < NP; b++)
        if (a != b && P[a].on && P[b].on && P[a].x < P[b].x && P[b].x - P[a].x < (space << 8) - 512)
          CHECK(0, "pipes %d px apart", (P[b].x - P[a].x) >> 8);
  }
  CHECK(state == S_PLAY && passed == score && score > 10, "held in the gaps: score %d", score);
  /* the gap does not kill; the cap and the shaft do */
  play(0);
  for (int i = 0; i < NP; i++) P[i].on = 0;
  spawn(&P[0], (BX - LW / 2) << 8);
  P[0].v = 0, P[0].o = 0;
  by = ((gap_top(&P[0]) + gap_bot(&P[0])) / 2) << 8;
  CHECK(!hits(), "in the gap");
  by = (gap_top(&P[0]) - 2) << 8;
  CHECK(hits(), "the top pipe");
  by = (gap_bot(&P[0]) + 2) << 8;
  CHECK(hits(), "the bottom pipe");
  P[0].x = (BX + 9 + 1) << 8; /* just ahead of the bird */
  by = (gap_top(&P[0]) - 10) << 8;
  CHECK(!hits(), "a pipe not reached yet");
  /* dead: down to the ground, then the game is over, the best kept */
  play(0);
  sv.best[0] = 3, score = 7;
  die();
  int t = 0;
  while (state != S_OVER && t < 1000) step(), t++;
  CHECK(state == S_OVER && (by >> 8) + 8 == GY && sv.best[0] == 7 && newbest, "game over after %d: best %d", t, sv.best[0]);
  /* No collisions (practice): nothing kills, nothing counts */
  sv.opt[O_NOCOLL] = 1;
  play(1);
  for (int i = 0; i < 3000; i++) play_step();
  CHECK(state == S_PLAY && (by >> 8) + 8 <= GY, "practice: still flying");
  score = 50;
  CHECK(!keep_best(), "practice: no best");
  sv.opt[O_NOCOLL] = 0;
  /* Speed up: faster every few points (Every 5 here), up to 4 px a frame */
  sv.opt[O_SPEEDUP] = 3;
  play(1);
  int sp = spd0;
  for (int i = 0; i < 20000 && state == S_PLAY; i++) {
    by = next_gap() << 8, vy = 0;
    int s0 = score;
    play_step();
    if (score != s0 && score % 5 == 0) {
      CHECK(spd0 > sp || spd0 >= 1024, "faster at %d: %d", score, spd0);
      sp = spd0;
    }
    if (score != s0 && score % 5) CHECK(spd0 == sp, "not faster at %d", score);
  }
  CHECK(spd0 <= 1024 && score > 60, "speed %d at %d", spd0, score);
  sv.opt[O_SPEEDUP] = opt_default[O_SPEEDUP];
  /* every gap from the one before: a bot that flaps under the gap's middle never dies, each mode and level */
  for (int gapo = 0; gapo < 3; gapo++)
    for (int jump = 0; jump < 5; jump++) {
      for (int i = 0; i < NOPT; i++) sv.opt[i] = opt_default[i];
      sv.opt[O_GAP] = (uint8_t)gapo, sv.opt[O_JUMP] = (uint8_t)jump, sv.opt[O_EVENTS] = 0;
      seed = 0x1234567u * (uint32_t)(gapo * 5 + jump + 1);
      play(1);
      int g = 0;
      for (; g < 60 * 120 && state == S_PLAY; g++) {
        if (bot_flaps()) flap();
        play_step();
      }
      CHECK(state == S_PLAY || score > 20, "gap %d jump %d: the bot died at %d (score %d)", gapo, jump, g, score);
    }
  /* every event, often, stacked: the gaps stay a flap wide, the pipes on the screen, the banner in range */
  for (int i = 0; i < NOPT; i++) sv.opt[i] = opt_default[i];
  sv.opt[O_EVENTS] = 3, sv.opt[O_STACK] = 1, sv.opt[O_MOVING] = 5, sv.opt[O_NOCOLL] = 1;
  int events = 0;
  for (int game = 0; game < 4; game++) {
    seed = 77 + (uint32_t)game;
    play(1);
    int last = 0;
    for (int i = 0; i < 60 * 300; i++) {
      if (bot_flaps()) flap();
      play_step();
      if (ban_e && ban_e != last) events++;
      last = ban_e;
      for (int k = 0; k < NP; k++)
        if (P[k].on) {
          int gt = gap_top(&P[k]), gb = gap_bot(&P[k]);
          if (gb - gt < apex + 20 || gt < 0 || gb > GY) {
            CHECK(0, "a pipe's gap %d..%d (apex %d)", gt, gb, apex);
            i = 1 << 30;
            break;
          }
        }
      if (spd < 0 || spd > 4096) {
        CHECK(0, "pipe speed %d", spd);
        break;
      }
    }
  }
  CHECK(events > 20, "events: %d", events);
  sv.opt[O_NOCOLL] = 0;
}

/* ---------------------------------------------------------------- the save */
static void saves(void) {
  memset(host_fs, 0, sizeof host_fs);
  load();
  CHECK(sv_sane() && sv.mode == 0 && !sv.best[0] && sv.opt[O_SPEED] == opt_default[O_SPEED], "no save: the defaults");
  sv.mode = 1, sv.best[0] = 9999, sv.best[1] = 17;
  for (int i = 0; i < NOPT; i++) sv.opt[i] = (uint8_t)((i * 7) % opt_count[i]);
  save_dirty = true;
  save();
  CHECK(!save_dirty, "saved");
  typeof(sv) was = sv;
  memset(&sv, 0, sizeof sv);
  load();
  CHECK(!memcmp(&sv, &was, sizeof sv), "the save should come back");
  uint32_t len = 0;
  const uint8_t *d = ef_read(SAVE_NAME, &len);
  uint8_t good[sizeof sv];
  memcpy(good, d, sizeof good);
  for (unsigned i = 0; i < sizeof good; i++)
    for (int b = 0; b < 8; b++) {
      uint8_t bad[sizeof good];
      memcpy(bad, good, sizeof bad);
      bad[i] ^= (uint8_t)(1 << b);
      ef_write(SAVE_NAME, bad, sizeof bad);
      load();
      CHECK(sv_sane(), "byte %u bit %d damaged: not sane", i, b);
    }
  uint32_t r = 3;
  for (int t = 0; t < 2000; t++) {
    uint8_t g[sizeof good];
    for (unsigned i = 0; i < sizeof g; i++) r = r * 1103515245u + 12345u, g[i] = (uint8_t)(r >> 16);
    g[0] = 'F', g[1] = 1;
    ef_write(SAVE_NAME, g, sizeof g);
    load();
    CHECK(sv_sane(), "garbage %d: not sane", t);
    new_game(); /* (and a game with those settings) */
    for (int i = 0; i < 600 && state == S_READY; i++) step();
  }
  memset(host_fs, 0, sizeof host_fs);
}

int main(void) {
  host_init();
  app();
  for (int i = 0; i < 128; i++) { /* (the sine, as main() makes it) */
    float x = i * (3.14159265f / 128), q = x * (3.14159265f - x);
    sn[i] = (int16_t)(16 * q / (49.348022f - 4 * q) * 256 + 0.5f);
    sn[i + 128] = (int16_t)-sn[i];
  }
  make_pipes();
  rules();
  saves();
  printf(fails ? "Flappy Bird: FAILED (%d)\n" : "Flappy Bird: ok\n", fails);
  return fails != 0;
}

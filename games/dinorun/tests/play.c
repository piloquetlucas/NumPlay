/* Chrome Dino on a computer, the app as a whole, with the sanitizers (make test, after tests/test_dino.c,
 * which checks Chrome's rules: the jump, ducking, the obstacles and collisions, the score and the speed-up):
 *
 *   - the save: the highest score comes back; a game over with a new high score writes it (and only then);
 *     the first version's file (the score as shown, 8 bytes) loads as 40 times its distance; a save damaged,
 *     cut, longer, of another version or too high loads as no score, and a damaged one is never taken for
 *     more than it could be;
 *   - the app: a game played by a jumping bot ends with its high score kept and shown again on the next
 *     start; the pause menu (Resume, Quit game?) works from the keys; 300 runs of 2000 frames with random
 *     keys (a fresh RAM each, the save kept between them and sometimes damaged), the screen checked;
 *   - frame pacing: every frame (a keyboard scan each) sleeps once, none waits busy. */
#define HOST_FRAME_ON_SCAN 1 /* (no wait for the screen: a frame is a turn of main's loop, a scan each) */
#define HOST_SKIP 1          /* (the scan before the loop) */
#include "host.h"
#define main game_main
#include "../src/main.c"
#undef main

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)
#define K(k) (1ull << (k))

static uint32_t saved_best(void) { /* the score in the save (version 2), or 0 */
  uint32_t len = 0;
  const uint8_t *s = ef_read(SAVE_NAME, &len);
  if (!s || len != 12 || memcmp(s, "DINO\2", 5)) return 0;
  return (uint32_t)s[8] | (uint32_t)s[9] << 8 | (uint32_t)s[10] << 16 | (uint32_t)s[11] << 24;
}

/* ---------------------------------------------------------------- the app (first: fresh RAM in each run) */
static uint64_t keys_none(uint32_t f) { return 0; }
/* OK, then a player that jumps when a cactus or a low pterodactyl comes near, and ducks under a middle one,
   until it has run 600 (then nothing): it crashes, sooner or later */
static uint64_t keys_bot(uint32_t f) {
  if (g.crashed && !hs->user[0]) hs->user[0] = f, hs->user[1] = (uint32_t)iceil(g.distance_ran);
  if (hs->user[0]) return 0;
  if (f < 10) return f >= 5 ? K(eadk_key_ok) : 0;
  if (actual_distance((uint32_t)iceil(g.distance_ran)) > 600 || !g.obstacle_count) return 0;
  const obstacle *o = &g.obstacles[0];
  int d = o->x - (trex.x + TREX_W), reach = (int)(g.current_speed * 9) + 10;
  if (d > reach || o->x + o->width < trex.x) return 0;
  if (o->type == &TYPE[PTERODACTYL] && o->y == 75) return K(eadk_key_down);
  if (o->type == &TYPE[PTERODACTYL] && o->y == 50) return 0;
  return K(eadk_key_ok);
}
static void after_bot(void) { hs->user[2] = g.highest_score, hs->user[3] = saved_best(); }
static void after_load(void) { hs->user[0] = g.highest_score; }
/* OK (start), then Back (pause), down, OK (Restart); Back, Back (resumed); Back, up, OK (Quit game?), OK (No,
   chosen first: the pause menu), OK (Quit game?), right (Yes), OK */
static uint64_t keys_menu(uint32_t f) {
  static const int seq[] = {eadk_key_ok,   eadk_key_back, eadk_key_down, eadk_key_ok, eadk_key_back,
                            eadk_key_back, eadk_key_back, eadk_key_up,   eadk_key_ok, eadk_key_ok,
                            eadk_key_ok,   eadk_key_right, eadk_key_ok};
  int i = (int)f / 20 - 1;
  if (host_replay) return 0; /* (opened again: the keys before) */
  if (i == 3 && f % 20 == 10) hs->user[4] = menu == MENU_NONE && g.playing && g.distance_ran < 60; /* (restarted) */
  if (i == 5 && f % 20 == 10) hs->user[1] = menu == MENU_NONE && g.playing;                        /* (resumed) */
  if (i == 8 && f % 20 == 10) hs->user[2] = menu == MENU_QUIT;
  if (i == 9 && f % 20 == 10) hs->user[3] = menu == MENU_PAUSE;
  return i >= 0 && i < 13 && f % 20 < 2 ? K(seq[i]) : 0;
}
static void after_menu(void) { hs->user[0] |= leave; } /* (left by Quit game, then opened again) */
static void put_save(const void *d, uint32_t len) {
  memset(host_fs, 0, sizeof host_fs);
  ef_write(SAVE_NAME, d, len);
  memcpy(hs->disk, host_fs, sizeof host_fs);
}
static const int keyset[] = {eadk_key_ok, eadk_key_ok, eadk_key_up, eadk_key_up, eadk_key_eight, eadk_key_down,
                             eadk_key_down, eadk_key_two, eadk_key_exe, eadk_key_left, eadk_key_right, eadk_key_back};
static void after_random(void) {
  if (g.highest_score >= 40000000u) host_problem("a high score of %u", g.highest_score);
  uint32_t s = actual_distance(g.highest_score);
  if (s > hs->user[0]) hs->user[0] = s;
}
static void app(void) {
  host_init();
  memset(hs->disk, 0, sizeof hs->disk);
  CHECK(host_run(600, keys_none, 3, after_load), "idle: %s", hs->msg);
  CHECK(hs->nosleep == 0 && hs->multisleep == 0 && hs->sleeps >= 598 && hs->slept == 13 * hs->sleeps,
        "idle: %u frames, %u sleeps of %u ms in all", hs->frames, hs->sleeps, hs->slept);
  /* a game: the bot to 600, then a crash; the high score kept, and shown on the next start */
  CHECK(host_run(3000, keys_bot, 3, after_bot), "a game: %s", hs->msg);
  CHECK(hs->nosleep == 0 && hs->multisleep == 0 && hs->overlong == 0, "a game: %u frames without a sleep", hs->nosleep);
  printf("pacing: %u frames, %u sleeps, %.1f ms asleep a frame (3 ms of work), %u pixels a frame\n", hs->frames,
         hs->sleeps, (double)hs->slept / hs->frames, hs->pixels / hs->frames);
  uint32_t best = hs->user[1];
  CHECK(hs->user[0] && best > 100 && hs->user[2] == best && hs->user[3] == best,
        "crashed at frame %u, at %u: high score %u, saved %u", hs->user[0], best, hs->user[2], hs->user[3]);
  CHECK(host_run(30, keys_none, 3, after_load), "again: %s", hs->msg);
  CHECK(hs->user[0] == best, "the high score on the next start: %u", hs->user[0]);
  /* the pause menu */
  CHECK(host_run(400, keys_menu, 3, after_menu), "menus: %s", hs->msg);
  CHECK(hs->user[0] && hs->user[1] && hs->user[2] && hs->user[3] && hs->user[4] && hs->launches == 2,
        "menus: left %u, restarted %u, resumed %u, Quit game? %u, No %u, opened %u times", hs->user[0], hs->user[4],
        hs->user[1], hs->user[2], hs->user[3], hs->launches);
  /* the save in the files: the first version, and damaged ones */
  static const uint8_t v1[8] = {'D', 'I', 'N', 'O', 0x39, 0x30, 0, 0}; /* 12345 as shown */
  put_save(v1, 8);
  CHECK(host_run(10, keys_none, 3, after_load) && hs->user[0] == 12345 * 40, "the first version: %u", hs->user[0]);
  uint8_t v2[12] = {'D', 'I', 'N', 'O', 2, 0, 0, 0, 0x40, 0x42, 0x0F, 0}; /* 1000000 */
  put_save(v2, 12);
  CHECK(host_run(10, keys_none, 3, after_load) && hs->user[0] == 1000000, "version 2: %u", hs->user[0]);
  uint32_t r = 9;
  for (int t = 0; t < 60; t++) {
    uint8_t bad[16];
    memset(bad, 0, sizeof bad);
    memcpy(bad, t & 1 ? v1 : v2, t & 1 ? 8 : 12);
    uint32_t len = t & 1 ? 8 : 12;
    r = r * 1664525u + 1013904223u;
    if (t < 8) len = (uint32_t)t * 2; /* cut short, or longer */
    else bad[(r >> 8) % len] = (uint8_t)(r >> 20);
    put_save(bad, len);
    CHECK(host_run(10, keys_none, 3, after_load), "save %d: %s", t, hs->msg);
    CHECK(hs->user[0] < 40000000u && (hs->user[0] == 0 || hs->user[0] == 12345 * 40 || hs->user[0] == 1000000 ||
                                      (len == 12 && bad[4] == 2) || (len == 8 && hs->user[0] % 40 == 0)),
          "save %d: a high score of %u", t, hs->user[0]);
  }
  static const uint8_t huge[12] = {'D', 'I', 'N', 'O', 2, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0x7F};
  put_save(huge, 12);
  CHECK(host_run(10, keys_none, 3, after_load) && hs->user[0] == 0, "too high: %u", hs->user[0]);
  /* random keys */
  memset(hs->disk, 0, sizeof hs->disk);
  uint32_t frames = 0, quits = 0, top = 0;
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
    bool ok = host_run(2000, host_random_keys, 1 + r % 6, after_random);
    CHECK(ok, "random run %d: %s", run, hs->msg);
    CHECK(hs->nosleep == 0 && hs->multisleep == 0, "random run %d: %u frames without a sleep", run, hs->nosleep);
    frames += hs->frames, quits += hs->launches - 1, top = hs->user[0] > top ? hs->user[0] : top;
    if (!ok) break;
  }
  printf("random keys: 300 runs of 2000 frames, %u in all (left and opened again %u times), high score %u\n", frames, quits, top);
  memset(host_fs, 0, sizeof host_fs);
}

/* ---------------------------------------------------------------- the save, in the game */
static void saves(void) {
  memset(host_fs, 0, sizeof host_fs);
  memset(&g, 0, sizeof g);
  load_best();
  CHECK(g.highest_score == 0, "no save: no high score");
  /* a game over below the high score writes nothing; above, it writes the new one */
  g.highest_score = 5000;
  g.distance_ran = 4000.5;
  game_over();
  CHECK(saved_best() == 0 && g.highest_score == 5000, "no new high score: nothing written");
  g.distance_ran = 7000.25;
  game_over();
  CHECK(saved_best() == 7001 && g.highest_score == 7001, "a new high score, rounded up: %u", saved_best());
  g.highest_score = 0;
  load_best();
  CHECK(g.highest_score == 7001, "read back: %u", g.highest_score);
  /* every bit of the file damaged: never more than a damaged byte could make, never a crash */
  uint8_t good[12];
  uint32_t len = 0;
  memcpy(good, ef_read(SAVE_NAME, &len), 12);
  for (int i = 0; i < 12; i++)
    for (int b = 0; b < 8; b++) {
      uint8_t bad[12];
      memcpy(bad, good, 12);
      bad[i] ^= (uint8_t)(1 << b);
      ef_write(SAVE_NAME, bad, 12);
      g.highest_score = 0;
      load_best();
      bool ok = i < 5 ? g.highest_score == 0 : i < 8 ? g.highest_score == 7001 : g.highest_score == (7001u ^ (1u << (8 * (i - 8) + b))) || g.highest_score == 0;
      CHECK(ok, "byte %d bit %d damaged: %u", i, b, g.highest_score);
    }
  memset(host_fs, 0, sizeof host_fs);
}

int main(void) {
  host_init();
  app();
  np_lz_unpack(SHEET_LZ, sizeof SHEET_LZ, sheet, sizeof sheet);
  saves();
  printf(fails ? "Chrome Dino (the app): FAILED (%d)\n" : "Chrome Dino (the app): ok\n", fails);
  return fails != 0;
}

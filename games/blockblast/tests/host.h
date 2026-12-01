/* The calculator on a computer, for a game's tests (tests/play.c includes this, then the game's src/main.c).
 * The same file in Snake, 2048, Pac-Man, Block Breaker, Flappy Bird and Chrome Dino.
 *
 * - Epsilon's file system: a buffer of records (host_fs) that the game's ef_read and ef_write work on, as on
 *   the calculator (epsilon_app.h's host version has none);
 * - the screen: every rectangle pushed is checked to be on it, then kept in fb;
 * - the clock: it only moves when the game sleeps, plus host_work ms a frame (its drawing), so a loop that
 *   waits for the time to pass without sleeping never ends: past HOST_BUSY calls to the clock or the keyboard
 *   without a sleep, it is reported as a busy loop;
 * - the keyboard: host_keys(frame) gives the keys held in each frame (a frame ends at each wait for the
 *   screen's refresh, or with HOST_FRAME_ON_SCAN at each keyboard scan, the first HOST_SKIP not checked for a
 *   sleep); from host_budget frames on, Home is held, which must end the game;
 * - host_run(): the game's main() in a child process (the RAM fresh, as the launcher gives it), with a file
 *   system kept across runs; what happened comes back in *hs. */
#ifndef HOST_H
#define HOST_H
#include <eadk.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../../common/epsilon_app.h"

/* ---------------------------------------------------------------- the file system */
#define HOST_FS 4096
static uint8_t host_fs[HOST_FS + 16];
static uint8_t *host_storage(uint32_t *size) {
  *size = HOST_FS;
  return host_fs;
}
#define epsilon_storage host_storage /* (what the game's epsilon_files.h opens) */

/* ---------------------------------------------------------------- what a run did */
typedef struct {
  uint32_t frames, scans, sleeps, slept;  /* frames ended; keyboard scans; sleeps, and their ms */
  uint32_t nosleep, multisleep, overlong; /* frames without a sleep; with more than one; sleeping over 20 ms */
  uint32_t pixels, bad_rects;             /* pixels pushed; rectangles off the screen */
  uint32_t launches, returned, upto;      /* times opened; main() returned; the frame it left at */
  int status;                             /* the child's exit status */
  uint32_t user[8];                       /* what a test keeps from the game while it runs */
  char msg[512];                          /* the first problem */
  uint8_t disk[HOST_FS + 16];             /* the file system, before and after the run */
} host_stats_t;
static host_stats_t *hs;
static host_stats_t host_local;

__attribute__((unused, format(printf, 1, 2))) static void host_problem(const char *f, ...) {
  if (hs->msg[0]) return;
  va_list a;
  va_start(a, f);
  vsnprintf(hs->msg, sizeof hs->msg, f, a);
  va_end(a);
}

/* ---------------------------------------------------------------- the clock, the keyboard, the screen */
#define HOST_BUSY 20000
#ifndef HOST_SKIP
#define HOST_SKIP 0
#endif
static uint64_t host_ms = 1000;
static uint32_t host_work = 3, host_frame, host_first, host_budget = 0xFFFFFFFFu, host_calls, host_frame_sleeps;
static uint32_t host_frame_slept;
static uint64_t (*host_keys)(uint32_t frame);
static bool host_replay; /* the keys of the frames before, as the game is opened again (see host_run) */
static uint16_t fb[240][320];

static void host_busy(void) {
  if (++host_calls <= HOST_BUSY) return;
  host_problem("a busy loop: %d calls to the clock or the keyboard without a sleep (frame %u)", HOST_BUSY, host_frame);
  fflush(stdout);
  _exit(3);
}
static void host_end_frame(void) {
  if (host_frame > host_first + HOST_SKIP) { /* (the frame before the first: the game starting) */
    hs->nosleep += !host_frame_sleeps, hs->multisleep += host_frame_sleeps > 1, hs->overlong += host_frame_slept > 20;
    if (!host_frame_sleeps) host_problem("frame %u: no sleep", host_frame);
  }
  host_frame++, hs->frames++;
  host_frame_sleeps = host_frame_slept = 0;
  host_ms += host_work;
  if (host_frame > host_budget + 600) {
    host_problem("Home held for 600 frames: the game did not end");
    _exit(4);
  }
}

uint64_t eadk_timing_millis(void) {
  host_busy();
  return host_ms;
}
void eadk_timing_msleep(uint32_t ms) {
  host_ms += ms, hs->sleeps++, hs->slept += ms, host_calls = 0, host_frame_sleeps++, host_frame_slept += ms;
}
void eadk_timing_usleep(uint32_t us) { eadk_timing_msleep((us + 999) / 1000); }
uint64_t eadk_keyboard_scan(void) {
  host_busy();
  hs->scans++;
#ifdef HOST_FRAME_ON_SCAN
  host_end_frame();
#endif
  if (host_frame >= host_budget) return 1ull << eadk_key_home;
  return host_keys ? host_keys(host_frame) : 0;
}
bool eadk_display_wait_for_vblank(void) {
#ifndef HOST_FRAME_ON_SCAN
  host_end_frame();
#endif
  return true;
}
static uint32_t host_rnd_state = 0x12345678u;
uint32_t eadk_random(void) {
  host_rnd_state = host_rnd_state * 1664525u + 1013904223u;
  return host_rnd_state;
}
void eadk_display_push_rect(eadk_rect_t r, const eadk_color_t *px) {
  if (r.x + r.width > 320 || r.y + r.height > 240) {
    hs->bad_rects++;
    host_problem("a rectangle off the screen: %d %d %d %d (frame %u)", r.x, r.y, r.width, r.height, host_frame);
    return;
  }
  hs->pixels += (uint32_t)r.width * r.height;
  for (int j = 0; j < r.height; j++)
    for (int i = 0; i < r.width; i++) fb[r.y + j][r.x + i] = px[j * r.width + i];
}
void eadk_display_push_rect_uniform(eadk_rect_t r, eadk_color_t c) {
  if (r.x + r.width > 320 || r.y + r.height > 240) {
    hs->bad_rects++;
    host_problem("a rectangle off the screen: %d %d %d %d (frame %u)", r.x, r.y, r.width, r.height, host_frame);
    return;
  }
  hs->pixels += (uint32_t)r.width * r.height;
  for (int j = 0; j < r.height; j++)
    for (int i = 0; i < r.width; i++) fb[r.y + j][r.x + i] = c;
}
void eadk_display_draw_string(const char *s, eadk_point_t p, bool large, eadk_color_t fg, eadk_color_t bg) {
  (void)fg, (void)bg;
  int w = large ? 10 : 7, h = large ? 18 : 14;
  if (p.x >= 320 || p.y + h > 240) host_problem("text off the screen at %d %d: %s", p.x, p.y, s), hs->bad_rects++;
  hs->pixels += (uint32_t)(strlen(s) * w * h);
}

/* ---------------------------------------------------------------- random keys */
static uint32_t host_kseed = 1, host_kuntil;
static uint64_t host_kheld;
static const int *host_kset;
static int host_kn;
static uint32_t host_krnd(void) {
  host_kseed ^= host_kseed << 13, host_kseed ^= host_kseed >> 17, host_kseed ^= host_kseed << 5;
  return host_kseed;
}
/* the keys held change every 1 to 24 frames: nothing, one key of the set, or two */
__attribute__((unused)) static uint64_t host_random_keys(uint32_t f) {
  if (f < host_kuntil) return host_kheld;
  uint32_t r = host_krnd();
  host_kuntil = f + 1 + r % 24;
  r = host_krnd();
  host_kheld = 0;
  if (r % 100 >= 40) host_kheld |= 1ull << host_kset[host_krnd() % (uint32_t)host_kn];
  if (r % 100 >= 92) host_kheld |= 1ull << host_kset[host_krnd() % (uint32_t)host_kn];
  return host_kheld;
}
__attribute__((unused)) static void host_random_setup(uint32_t seed, const int *set, int n) {
  host_kseed = seed * 2654435761u | 1, host_kuntil = 0, host_kheld = 0, host_kset = set, host_kn = n;
}

/* ---------------------------------------------------------------- a run of the game's main() */
int game_main(void);
static void host_init(void) {
  if (hs) return;
  hs = mmap(NULL, sizeof *hs, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  if (hs == MAP_FAILED) hs = &host_local;
}
/* main() with the file system in hs->disk (written back there), keys(frame), for `frames` frames then Home;
   check() (if any) looks at the game each time main() returned. When the game leaves by itself (Quit game), it
   is opened again, with the RAM as fresh, until the frames are played. Call it before the tests touch the game:
   each run starts from this process's RAM. True if all went well. */
__attribute__((unused)) static bool host_run(uint32_t frames, uint64_t (*keys)(uint32_t), uint32_t work,
                                             void (*check)(void)) {
  host_init();
  uint8_t disk[sizeof hs->disk];
  memcpy(disk, hs->disk, sizeof disk);
  memset(hs, 0, sizeof *hs);
  memcpy(hs->disk, disk, sizeof disk);
  fflush(stdout);
  for (uint32_t from = 0; from < frames;) {
    hs->launches++;
    pid_t pid = fork();
    if (pid == 0) {
      alarm(300);
      memcpy(host_fs, hs->disk, sizeof host_fs);
      host_replay = true;
      for (uint32_t f = 0; keys && f < from; f++) keys(f); /* (the keys as they were: random keys go on) */
      host_replay = false;
      host_keys = keys, host_budget = frames, host_work = work, host_frame = from, host_first = from, host_calls = 0;
      game_main();
      hs->returned++;
      memcpy(hs->disk, host_fs, sizeof host_fs);
      hs->upto = host_frame;
      if (check) check();
      fflush(stdout);
      _exit(hs->msg[0] ? 5 : 0);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    hs->status = st;
    if (WIFSIGNALED(st)) host_problem("killed by signal %d", WTERMSIG(st));
    else if (WEXITSTATUS(st) && !hs->msg[0]) host_problem("exit status %d (a sanitizer's report above)", WEXITSTATUS(st));
    if (hs->msg[0] || !WIFEXITED(st) || WEXITSTATUS(st)) return false;
    from = hs->upto > from ? hs->upto : from + 1;
  }
  return true;
}
#endif

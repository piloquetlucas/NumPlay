/* Hill Climb Racing for the NumWorks calculator.
 *
 * Inspired by Hill Climb Racing by Fingersoft, not affiliated with them.
 * Made by Mason Chen as part of NumPlay. */
#include "game.h"
#include "gfx.h"
#include "plat.h"

#ifndef HOST
#ifndef NP_PORT /* (another target: platform/port.mk names the app) */
const char eadk_app_name[] __attribute__((section(".rodata.eadk_app_name"))) = "Hill Climb";
const uint32_t eadk_api_level __attribute__((section(".rodata.eadk_api_level"))) = 0;
#endif

uint32_t perf_frames __attribute__((used));   /* read by tools/emu.py: drawings, the slowest period's work (ms), */
uint32_t perf_max __attribute__((used));      /* the periods whose work went past 33 ms */
uint32_t perf_slow __attribute__((used));

int main(void) {
  /* the band drawn into lives on main's stack, leaving the app's RAM to the physics */
  uint16_t band[SCREEN_W * GFX_BAND] __attribute__((aligned(4)));
  gfx_init(band);
  plat_begin();
  game_init();
  /* the game's frames at 60 a second, two by two: drawn 30 times a second at most (a drawing for up to 6 frames
   * when late), and only when the picture changes (game_look); the time left over is slept */
  uint32_t next = plat_millis() * 3;   /* in thirds of a millisecond: 100 a period of two frames */
  uint32_t look = 0;
  bool drawn = false;
  while (g_running) {
    uint32_t t0 = plat_millis(), now = t0 * 3;
    int n = 0;
    while ((int32_t)(now - next) >= 0 && n < 6 && g_running) {
      game_frame(plat_keys());
      if (n & 1) next += 100;
      n++;
    }
    if (!g_running) break;
    if ((int32_t)(now - next) > 300) next = now;   /* far behind: do not rush */
    if (n) {
      uint32_t l = game_look();
      if (!drawn || l != look) {
        game_draw();
        look = l, drawn = true;
        perf_frames++;
      }
      uint32_t dt = plat_millis() - t0;
      if (perf_frames > 30) {
        if (dt > perf_max) perf_max = dt;
        if (dt > 33) perf_slow++;
      }
    }
    int32_t wait = (int32_t)(next - plat_millis() * 3) / 3;
    plat_sleep(wait > 1 ? (uint32_t)wait : 1);
  }
  return plat_end();
}
#endif

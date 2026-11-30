#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("Os")
#endif
/* Little pictures (icons.h): the game's own (data.c), at the size nearest. */
#include "data.h"
#include "draw.h"
#include "icons.h"

void icon(int which, float x, float y, float s) {
  /* (only the sizes the screens ask for are kept: one missing, the other is drawn) */
  static const Image *const pics[2][ICON_COUNT] = {
    {NULL, &im_key, &im_board, &im_jetpack, &im_sneakers, &im_magnet, &im_double, &im_mystery, &im_headstart, &im_booster,
     &im_check, &im_lock, &im_star, NULL, NULL, NULL},
    {&im_coin_s, &im_key_s, &im_board_s, &im_jetpack_s, &im_sneakers_s, &im_magnet_s, &im_double_s, NULL, NULL, NULL,
     &im_check_s, NULL, &im_star_s, &im_trophy_s, NULL, NULL},
  };
  const Image *im = pics[s < 19][which];
  if (!im) im = pics[s >= 19][which];
  if (!im) return;
  d_image((int)(x - (float)im->w / 2 + 0.5f), (int)(y - (float)im->h / 2 + 0.5f), im);
}

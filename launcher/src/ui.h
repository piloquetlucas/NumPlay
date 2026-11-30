#ifndef NP_UI_H
#define NP_UI_H
#include "gfx.h"

/* Sets up the launcher's buffers in the arena (again after each game). */
void ui_init(void);
/* Sleeps until a key is pressed: its K_* (held arrows repeat). */
uint32_t ui_wait_key(void);

/* Key presses with auto-repeat for held arrows. */
typedef struct {
  uint32_t held, since, next;
} ui_keys_t;
uint32_t ui_poll(ui_keys_t *k);

float ui_ease_out(float t);
float ui_ease_in_out(float t);
float ui_approach(float value, float target, float dt, float tau);

/* A frame: renders the whole screen after the next vertical blank. */
void ui_frame(gfx_scene_t scene, void *ctx);

/* Common pieces */
void ui_button(int x, int y, int w, int h, const char *label, bool selected, uint32_t accent, int a256);
void ui_key_hint(int x, int baseline, const char *key, const char *label, color_t c);
#endif

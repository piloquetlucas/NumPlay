/* Dune's pictures and font (art.c, made by tools/data.py from the web build, then tools/shrink.py). */
#ifndef DN_ART_H
#define DN_ART_H
#include <stdint.h>

/* 4-bit pictures with 16 colours (index 0 transparent): stored as they are, or as rows of runs */
typedef struct { uint16_t w, h; const uint16_t *pal; const uint8_t *px; } dn_raw;
/* (w, h: the size it's drawn at; kept at 1 / z of it: rows holds h / z rows, rounded up, of w / z pixels;
   rows and data in RAM, unpacked from art_packed by unpack.c while its landscape or the shop shows) */
typedef struct { uint16_t w, h; const uint16_t *pal; const uint16_t *rows; const uint8_t *data; uint8_t z; } dn_rle;
/* white pictures: 4-bit coverage (drawn z times as big by mask_scaled(); z = 1 for mask()) */
typedef struct { uint16_t w, h; const uint8_t *px; uint8_t z; } dn_mask;
/* a sky: a picture (scale 1 or 2) or, when pic is 0, a colour for each row */
typedef struct { uint8_t scale; uint8_t n; const uint16_t *rows; const dn_rle *pic; } dn_sky;
/* Bango Pro: each glyph's box, its offset from the pen (y from the baseline), advance and coverage (2 bits a
   pixel, 4 to a byte lowest first, from byte off) */
typedef struct { uint8_t w, h; int8_t x, y; uint8_t adv; uint16_t off; } dn_glyph;
typedef struct { const char *chars; uint8_t count, base; const dn_glyph *g; const uint8_t *px; } dn_font;
/* the shop, as the game's BALLS and LANDSCAPES: trail gradient type (0 down, 1 along, 2 checks, 3 round from
   (cx, d/2), 4 dots), its size d, colours (0xRRGGBB) and the anchor's offset (offsetY x 100) */
typedef struct { const char *name; uint16_t price; uint8_t rotates, type, d, n; int8_t cx, oy; const uint32_t *colors; } dn_ball_info;
typedef struct { const char *name; uint16_t price; uint32_t surface, line, sky, ground; } dn_land_info;

extern const dn_raw art_shopball0;
extern const dn_raw art_shopball1;
extern const dn_raw art_shopball2;
extern const dn_raw art_shopball3;
extern const dn_raw art_shopball4;
extern const dn_raw art_shopball5;
extern const dn_raw art_shopball6;
extern const dn_raw art_shopball7;
extern const dn_raw art_shopball8;
extern const dn_raw art_shopball9;
extern const dn_raw art_shopball10;
extern const dn_raw art_shopball11;
extern const dn_raw art_shopball12;
extern const dn_raw art_shopball13;
extern const dn_raw art_shopball14;
extern const dn_raw art_shopball15;
extern const dn_raw art_shopball16;
extern const dn_raw art_shopball17;
extern const dn_raw art_shopball18;
extern const dn_raw art_shopball19;
extern const dn_raw art_shopball20;
extern const dn_raw art_shopball21;
extern const dn_raw art_shopball22;
extern const dn_raw art_shopball23;
extern const dn_raw art_shopball24;
extern const dn_raw art_shopball25;
extern const dn_raw *const art_balls[26];
extern const dn_raw *const art_shopballs[26];
extern const dn_raw art_coin;
extern const dn_raw art_coin_big;
extern const dn_mask art_crown;
extern const dn_raw art_play;
extern const dn_raw art_shop;
extern const dn_mask art_cat_balls;
extern const dn_mask art_cat_lands;
extern const dn_mask art_lock;
extern const int8_t art_logo_dx, art_logo_dy;
extern const dn_mask art_logo;
extern const dn_mask art_guide;
extern dn_rle art_card0;
extern dn_rle art_preview0;
extern dn_rle art_card1;
extern dn_rle art_preview1;
extern dn_rle art_card2;
extern dn_rle art_preview2;
extern dn_rle art_card3;
extern dn_rle art_preview3;
extern dn_rle art_card4;
extern dn_rle art_preview4;
extern dn_rle art_card5;
extern dn_rle art_preview5;
extern dn_rle art_card6;
extern dn_rle art_preview6;
extern const dn_rle *const art_cards[7];
extern const dn_rle *const art_previews[7];
extern dn_rle art_sky0_pic;
extern dn_rle art_sky1_pic;
extern dn_rle art_sky4_pic;
extern dn_rle art_sky5_pic;
extern dn_rle art_dunes;
extern dn_rle art_moon;
extern dn_rle art_land1;
extern dn_rle art_land2;
extern dn_rle art_sun;
extern dn_rle art_hills_far;
extern dn_rle art_vulcan;
extern dn_rle art_vulcan_fire;
extern dn_rle art_hills_close;
extern dn_rle art_mush1;
extern dn_rle art_mush_far;
extern dn_rle art_mush_purple;
extern dn_rle art_mush_close;
extern dn_rle art_stars;
extern dn_rle art_planet0;
extern dn_rle art_planet1;
extern dn_rle art_planet2;
extern dn_rle art_planet3;
extern dn_rle art_planet4;
extern dn_rle art_snow_far;
extern dn_rle art_snow_close;
extern dn_rle art_flakes2;
extern dn_rle art_flakes1;
extern dn_rle art_candy_far;
extern dn_rle art_candy_close;
extern dn_rle art_candy1;
extern dn_rle art_candy2;
extern dn_rle art_candy3;
extern dn_rle art_cloud;
extern dn_rle art_earth0;
extern dn_rle art_earth1;
extern dn_rle art_earth2;
extern dn_rle art_earth3;
extern dn_rle art_earth4;
extern dn_rle art_earth6;
extern const dn_sky *const art_skies[7];
extern const dn_rle *const art_earths[7];
extern const dn_ball_info art_ball_info_[26];
extern const dn_land_info art_land_info_[7];
extern const dn_font art_f13;
extern const dn_font art_f21;
extern const dn_font art_f32;
extern const dn_font art_f39;
extern const dn_font art_d18;
extern const dn_font art_d50;
/* ---- the pictures of runs, packed (tools/shrink.py, games/common/np_px.h): art_groups[g] to art_groups[g + 1] in art_packed are
   group g's: the landscapes' 0 to 6, the shop's cards 7, the previews 8 to 14. n: its packed bytes; ram: its rows and runs */
typedef struct { dn_rle *p; const uint8_t *z; uint16_t n, ram; } dn_packed;
extern const dn_packed art_packed[53];
extern const uint8_t art_groups[16];
/* the small pictures' pixels (dn_raw's and dn_mask's px), unpacked from art_ram_z at the start */
extern uint8_t art_ram[21631];
extern const uint8_t art_ram_z[10430];
#define DN_LAND_RAM 22068
#define DN_CARDS_RAM 6354
#define DN_PREVIEW_RAM 1476
#define DN_PACKED_W 819
#define DN_PACKED 53
/* the small pictures, then the pictures of a landscape, of the shop's cards, of a preview: unpacked if they   aren't (unpack.c) */
void dn_art_start(void);
void dn_art_land(int land);
void dn_art_cards(void);
void dn_art_preview(int i);
/* (the tests) the group a picture is in, unpacked */
void dn_art_of(const dn_rle *p);
#endif

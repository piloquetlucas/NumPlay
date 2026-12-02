/* The pictures of runs (art.h's dn_rle), packed in art.c by tools/shrink.py (games/common/np_px.h): a landscape's,
 * the shop's cards and a preview are unpacked into RAM, as the rows of runs draw.c reads, when they show. */
#include <string.h>
#include "art.h"
#include "../../common/np_px.h"

static uint16_t land_ram[(DN_LAND_RAM + 1) / 2], cards_ram[(DN_CARDS_RAM + 1) / 2], preview_ram[(DN_PREVIEW_RAM + 1) / 2];
static uint16_t probs[NP_PX_PROBS(4, 4)];
static uint8_t rows3[3 * (DN_PACKED_W + 3)];
/* what's unpacked: the small pictures, the landscape + 1, the cards, the preview + 1 (0: nothing) */
static int start_in, land_in, cards_in, preview_in;

void dn_art_start(void) {
  if (start_in) return;
  np_px m;
  np_px_begin(&m, art_ram_z, sizeof art_ram_z, probs, 4, 4, 0, 0);
  np_px_unpack(&m, art_ram, sizeof art_ram, rows3, DN_PACKED_W);
  start_in = 1;
}

/* a row of colour indices to runs (tools/shrink.py's rle_row()): a byte >= 128 is a run of (byte - 127) pixels of
 * the colour in the next byte; below 128, (byte + 1) pixels follow, two to a byte */
typedef struct {
  uint16_t *rows;
  uint8_t *data;
  uint32_t at, cap;
  int w;
} runs;

static void put(runs *o, unsigned v) {
  if (o->at < o->cap) o->data[o->at] = (uint8_t)v;
  o->at++;
}

static void row_runs(void *ctx, int y, const uint8_t *row) {
  runs *o = (runs *)ctx;
  int w = o->w, x = 0;
  o->rows[y] = (uint16_t)o->at;
  while (x < w) {
    int e = x + 1;
    while (e < w && row[e] == row[x] && e - x < 128) e++;
    if (e - x >= 3 || !row[x]) {
      put(o, (unsigned)(127 + e - x)), put(o, row[x]);
      x = e;
      continue;
    }
    int s = x;
    while (x < w && x - s < 128) {
      if (!row[x] || (x + 2 < w && row[x] == row[x + 1] && row[x] == row[x + 2])) break;
      x++;
    }
    put(o, (unsigned)(x - s - 1));
    for (int i = s; i < x; i += 2) put(o, (unsigned)(row[i] << 4 | (i + 1 < x ? row[i + 1] : 0)));
  }
}

static void unpack_group(int g, uint16_t *ram, uint32_t cap) {
  uint8_t *at = (uint8_t *)ram, *end = at + cap;
  for (int i = art_groups[g]; i < art_groups[g + 1]; i++) {
    const dn_packed *k = &art_packed[i];
    dn_rle *p = k->p;
    int z = p->z, w = (p->w + z - 1) / z, h = (p->h + z - 1) / z;
    if (at + k->ram > end) break;   /* (never with the game's own pictures) */
    runs o = {(uint16_t *)(void *)at, at + 2 * (h + 1), 0, k->ram - 2u * (uint32_t)(h + 1), w};
    np_px m;
    np_px_begin(&m, k->z, k->n, probs, 4, 4, 0, 0);
    np_px_image(&m, w, h, 4, rows3, row_runs, &o);
    o.rows[h] = (uint16_t)(o.at < o.cap ? o.at : o.cap);
    p->rows = o.rows, p->data = o.data;
    at += k->ram;
  }
}

void dn_art_land(int land) {
  if (land < 0 || land > 6 || land_in == land + 1) return;
  unpack_group(land, land_ram, sizeof land_ram);
  land_in = land + 1;
}

void dn_art_cards(void) {
  if (cards_in) return;
  unpack_group(7, cards_ram, sizeof cards_ram);
  cards_in = 1;
}

void dn_art_preview(int i) {
  if (i < 0 || i > 6 || preview_in == i + 1) return;
  unpack_group(8 + i, preview_ram, sizeof preview_ram);
  preview_in = i + 1;
}

void dn_art_of(const dn_rle *p) {
  dn_art_start();
  for (int g = 0; g < 15; g++)
    for (int i = art_groups[g]; i < art_groups[g + 1]; i++)
      if (art_packed[i].p == p) {
        if (g < 7) dn_art_land(g);
        else if (g == 7) dn_art_cards();
        else dn_art_preview(g - 8);
        return;
      }
}

/* Among Us: the pictures, fonts and the ship in data.bin: "AUS2", the counts, where each blob starts (bit 31: packed,
 * its size then DEFLATE), then each picture's blob and offset in it. Packed blobs are unpacked into RAM when needed:
 * the ship's blocks around the camera, a screen's bank of pictures, the kill's frames. */
#include <string.h>
#include "inflate.h"
#include "res.h"

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t nblobs(void) { return rd32(au_data + 4); }
static uint32_t blob_at(int id) { return rd32(au_data + 16 + 4 * id); }
static bool packed(int id) { return blob_at(id) >> 31; }
const void *blob(int id) { return au_data + (blob_at(id) & 0x7FFFFFFF); }

/* ---- the RAM: the ship's cache, then a bank, then the kill's two frames ---- */
#define SHIP_SLOTS (SHIP_VCOLS * SHIP_VROWS)
#define SHIP_BYTES (SHIP_SLOTS * SHIP_BLOCK * SHIP_BLOCK)
/* (the cameras' views and a block to make them from, over the ship's cache) */
#define CAMS_BYTES (4 * CAMS_SW * CAMS_H + SHIP_BLOCK * SHIP_BLOCK)
#define SHIP_AREA (SHIP_BYTES > CAMS_BYTES ? SHIP_BYTES : CAMS_BYTES)
#define BANK_AT ((SHIP_AREA + 3) & ~3)
#define SMALL_AT (BANK_AT + ((BANK_MAX + 3) & ~3))
#define SMALL ((KILL_PIC_MAX + 3) & ~3)
#define ARENA (SMALL_AT + 2 * SMALL)
static uint32_t arena_words[ARENA / 4];
#define RAM ((uint8_t *)arena_words)

static int slot_id[3] = {-1, -1, -1};
int res_bank_loads;

static const void *unpack(int id, int slot) {
  uint8_t *dst = RAM + (slot ? SMALL_AT + (slot - 1) * SMALL : BANK_AT);
  if (slot_id[slot] == id) return dst;
  const uint8_t *z = (const uint8_t *)blob(id);
  uint32_t size = rd32(z), cap = slot ? SMALL : BANK_MAX;
  uint32_t zlen = (blob_at(id + 1) & 0x7FFFFFFF) - (blob_at(id) & 0x7FFFFFFF) - 4;
  if (!slot) res_bank_loads++;
  if (size > cap || inflate_raw(z + 4, zlen, dst, cap) != (int32_t)size) {
    /* (never with the game's own data) */
    memset(dst, 0, 16);
    slot_id[slot] = -1;
    return dst;
  }
  slot_id[slot] = id;
  return dst;
}

static uint32_t core_words[(CORE_SIZE + 3) / 4];
static bool core_made;
const uint8_t *core(uint32_t off) {
  if (!core_made) {
    const uint8_t *z = (const uint8_t *)blob(CORE_BLOB);
    uint32_t zlen = (blob_at(CORE_BLOB + 1) & 0x7FFFFFFF) - (blob_at(CORE_BLOB) & 0x7FFFFFFF) - 4;
    inflate_raw(z + 4, zlen, (uint8_t *)core_words, CORE_SIZE);
    core_made = true;
  }
  return (const uint8_t *)core_words + off;
}

static const Pic *pic_from(int id, int slot) {
  if (id < 0 || id >= N_PICS) return 0;
  uint32_t e = rd32(au_data + 16 + 4 * (nblobs() + 1) + 4 * id);
  if (e == 0xFFFFFFFF) return 0;
  int b = (int)(e >> 20);
  const uint8_t *base = b == CORE_BLOB ? core(0) : packed(b) ? (const uint8_t *)unpack(b, slot) : (const uint8_t *)blob(b);
  return (const Pic *)(const void *)(base + (e & 0xFFFFF));
}

const Pic *pic(int id) { return pic_from(id, 0); }
const Pic *pic_in(int id, int slot) { return pic_from(id, slot); }

/* ---- the ship's blocks ---- */

ShipView ship_view;
static int16_t ship_tag[SHIP_SLOTS] = {[0 ... SHIP_SLOTS - 1] = -1};
static int tmp_tag = -1;
static bool cams_made;

static const uint8_t *block_unpack(int b, uint8_t *dst) {
  const uint8_t *s = (const uint8_t *)blob(BLOB_SHIP);
  const ShipHead *H = ship_head();
  const uint8_t *offs = s + sizeof(ShipHead);
  uint32_t at = rd32(offs + 4 * b), end = rd32(offs + 4 * (H->bw * H->bh));
  if (!at) return 0;
  if (inflate_raw(s + at, end - at, dst, SHIP_BLOCK * SHIP_BLOCK) != SHIP_BLOCK * SHIP_BLOCK)
    memset(dst, 0, SHIP_BLOCK * SHIP_BLOCK);   /* (never with the game's own data) */
  return dst;
}

static bool block_empty(int b) { return !rd32((const uint8_t *)blob(BLOB_SHIP) + sizeof(ShipHead) + 4 * b); }

void ship_prepare(int cx, int cy) {
  const ShipHead *H = ship_head();
  int bx0 = fdiv(fdiv(cx, SHIP_S), SHIP_BLOCK), by0 = fdiv(fdiv(cy, SHIP_S), SHIP_BLOCK);
  int bx1 = fdiv(fdiv(cx + SCREEN_W - 1, SHIP_S), SHIP_BLOCK), by1 = fdiv(fdiv(cy + SCREEN_H - 1, SHIP_S), SHIP_BLOCK);
  ship_view.bx0 = bx0, ship_view.by0 = by0;
  bool used[SHIP_SLOTS] = {0};
  int want[SHIP_SLOTS], nwant = 0;
  if (cams_made) {
    /* (the cameras' views were over the cache) */
    cams_made = false;
    tmp_tag = -1;
    for (int k = 0; k < SHIP_SLOTS; k++) ship_tag[k] = -1;
  }
  for (int r = 0; r < SHIP_VROWS; r++)
    for (int c = 0; c < SHIP_VCOLS; c++) {
      int bx = bx0 + c, by = by0 + r;
      ship_view.blk[r][c] = 0;
      if (bx > bx1 || by > by1 || bx < 0 || by < 0 || bx >= H->bw || by >= H->bh) continue;
      int b = by * H->bw + bx;
      if (block_empty(b)) continue;
      int k = 0;
      while (k < SHIP_SLOTS && ship_tag[k] != b) k++;
      if (k < SHIP_SLOTS) {
        used[k] = true;
        ship_view.blk[r][c] = RAM + k * SHIP_BLOCK * SHIP_BLOCK;
      } else
        want[nwant++] = r * SHIP_VCOLS + c;
    }
  /* the blocks not there yet, in slots the screen doesn't show */
  int k = 0;
  for (int n = 0; n < nwant; n++) {
    while (used[k]) k++;
    int r = want[n] / SHIP_VCOLS, c = want[n] % SHIP_VCOLS, b = (by0 + r) * H->bw + bx0 + c;
    used[k] = true;
    ship_tag[k] = (int16_t)b;
    ship_view.blk[r][c] = block_unpack(b, RAM + k * SHIP_BLOCK * SHIP_BLOCK);
  }
}

uint8_t *ship_cams(bool *ready) {
  *ready = cams_made;
  if (!cams_made) {
    for (int k = 0; k < SHIP_SLOTS; k++) ship_tag[k] = -1;
    tmp_tag = -1;
    cams_made = true;
  }
  return RAM;
}

const uint8_t *ship_block_tmp(int bx, int by) {
  const ShipHead *H = ship_head();
  if (bx < 0 || by < 0 || bx >= H->bw || by >= H->bh) return 0;
  int b = by * H->bw + bx;
  uint8_t *dst = RAM + SHIP_AREA - SHIP_BLOCK * SHIP_BLOCK;
  if (block_empty(b)) return 0;
  if (tmp_tag != b) {
    /* (the last slot of the cache: no longer the block it held) */
    for (int k = 0; k < SHIP_SLOTS; k++)
      if ((k + 1) * SHIP_BLOCK * SHIP_BLOCK > SHIP_AREA - SHIP_BLOCK * SHIP_BLOCK) ship_tag[k] = -1;
    block_unpack(b, dst);
    tmp_tag = b;
  }
  return dst;
}

/* ---- borrowed: the end of the RAM (the bank and the kill's frames, and the ship's last blocks if need be) ---- */
#define BORROW_MIN 22528   /* (game.c: the packed game, its packer's table and its copy) */
uint8_t *scratch_borrow(uint32_t *size) {
  uint32_t at = ARENA > BORROW_MIN && BANK_AT > ARENA - BORROW_MIN ? ARENA - BORROW_MIN : BANK_AT;
  if (ARENA <= BORROW_MIN) at = 0;
  at &= ~3u;
  slot_id[0] = slot_id[1] = slot_id[2] = -1;
  for (int k = 0; k < SHIP_SLOTS; k++)
    if ((k + 1) * SHIP_BLOCK * SHIP_BLOCK > (int)at) ship_tag[k] = -1;
  if (at < SHIP_AREA) tmp_tag = -1, cams_made = false;
  *size = ARENA - at;
  return RAM + at;
}

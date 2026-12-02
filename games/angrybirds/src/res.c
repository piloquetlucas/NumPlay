/* The tables of data.bin (res.h): "ABD2", their count, then where each one starts and its size. */
#include <string.h>
#include "res.h"

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

const void *res_section(int id, uint32_t *size) {
  const uint8_t *e = ab_data + 8 + 8 * id;
  if (size) *size = rd32(e + 4);
  return ab_data + rd32(e);
}

const Material *res_material(int i) { return (const Material *)res_section(D_MATERIALS, 0) + i; }
const Type *res_type(int i) { return (const Type *)res_section(D_TYPES, 0) + i; }
const Shape *res_shape(int i) { return (const Shape *)res_section(D_SHAPES, 0) + i; }
const LevelInfo *res_level(int i) { return (const LevelInfo *)res_section(D_LEVELS, 0) + i; }
const TypeArt *res_type_art(int type) { return (const TypeArt *)res_section(D_TYPE_SPRITES, 0) + type; }
const uint8_t *res_level_stream(int level, uint32_t *len) {
  uint32_t size;
  const uint8_t *s = (const uint8_t *)res_section(D_LEVEL_STREAMS, &size);
  uint32_t end = level + 1 < LEVEL_COUNT ? res_level(level + 1)->off : size;
  *len = end - res_level(level)->off;
  return s + res_level(level)->off;
}
uint32_t res_level_silver(int level) { return res_level(level)->silver * 100u; }
uint32_t res_level_gold(int level) { return res_level(level)->gold * 100u; }
uint32_t res_level_eagle(int level) { return res_level(level)->eagle * 100u; }

static const Pair *pair(int a, int b) {
  const Pair *p = (const Pair *)res_section(D_PAIRS, 0);
  int lo = 0, hi = PAIR_COUNT - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2, key = p[mid].a << 8 | p[mid].b, want = a << 8 | b;
    if (key == want) return &p[mid];
    if (key < want) lo = mid + 1;
    else hi = mid - 1;
  }
  return 0;
}
float res_damage(int a, int b) {
  const Pair *p = pair(a, b);
  return p ? p->damage : 1.0f;
}
float res_velocity(int a, int b) {
  const Pair *p = pair(a, b);
  return p ? p->velocity : 1.0f;
}

int res_episode_first(int e) { return ((const uint16_t *)res_section(D_EPISODES, 0))[2 * e]; }
int res_episode_count(int e) { return ((const uint16_t *)res_section(D_EPISODES, 0))[2 * e + 1]; }
int res_episode_of(int level) { return res_level(level)->episode; }
int res_story_before(int level) {
  uint8_t s = ((const uint8_t *)res_section(D_STORY_BEFORE, 0))[level];
  return s == 0xFF ? -1 : s;
}
int res_story_after(int level) {
  uint8_t s = ((const uint8_t *)res_section(D_STORY_AFTER, 0))[level];
  return s == 0xFF ? -1 : s;
}
int res_golden(int i) { return ((const uint8_t *)res_section(D_GOLDEN, 0))[i]; }
int res_unlock(int level) {
  uint32_t n;
  const uint16_t *u = (const uint16_t *)res_section(D_UNLOCKS, &n);
  for (uint32_t k = 0; k + 1 < n / 2; k += 2)
    if (u[k] == level) return u[k + 1];
  return -1;
}

int res_episode_pic(int e) { return ((const uint16_t *)res_section(D_EPISODE_PICS, 0))[e]; }
int res_story_pic(int s) { return ((const uint16_t *)res_section(D_STORY_PICS, 0))[s]; }
const Pic *res_pic(int i) { return (const Pic *)res_section(D_PICTURES, 0) + i; }
const uint16_t *res_pic_palette(const Pic *p) { return (const uint16_t *)res_section(D_PALETTES, 0) + p->pal; }
/* ------------------------------------------------------------------ the pictures read back */
/* Their pixels are coded (tools/shrink.py code_picture: LZMA's adaptive binary range coder, each index a tree of 4
   bits whose probabilities the index left of it and the one above it choose); read back here into `cache`, one after
   the other, the first time they are drawn; when it is full, it starts over (a level's or the menus' all fit:
   PIC_CACHE). */
_Static_assert(PIC_CACHE / 4 < 0xFFFF, "the cache's offsets in 16 bits");
static uint8_t cache[PIC_CACHE] __attribute__((aligned(4)));
static uint16_t cached[PICTURE_COUNT];   /* where each one is in it, in words, + 1 (0: not there) */
static uint32_t cache_used;
static uint8_t *scratch;
#ifdef HOST
static uint16_t host_scratch[RES_SCRATCH / 2];
#endif

void res_scratch(void *mem) { scratch = mem; }
void res_forget(void) {
  memset(cached, 0, sizeof cached);
  cache_used = 0;
}

typedef struct {
  const uint8_t *p, *end;
  uint32_t range, code;
} Coder;
static inline uint32_t next_byte(Coder *c) { return c->p < c->end ? *c->p++ : 0; }

static bool read_back(const Pic *p, uint8_t *out) {
  uint8_t *mem = scratch;
#ifdef HOST
  if (!mem) mem = (uint8_t *)host_scratch;
#endif
  if (!mem || p->w > 512) return false;
  uint16_t *prob = (uint16_t *)(void *)mem;
  uint8_t *rows = mem + 2 * 16 * 16 * 16;   /* the row above, then this one (indices) */
  for (int i = 0; i < 16 * 16 * 16; i++) prob[i] = 1024;
  const Pic *t = res_pic(0);
  uint32_t size, i = (uint32_t)(p - t);
  const uint8_t *px = (const uint8_t *)res_section(D_PIXELS, &size);
  Coder c = {px + p->off, px + (i + 1 < PICTURE_COUNT ? t[i + 1].off : size), 0xFFFFFFFFu, 0};
  for (int k = 0; k < 4; k++) c.code = c.code << 8 | next_byte(&c);
  int w = p->w;
  uint32_t at = 0;
  memset(out, 0, ((uint32_t)w * p->h + 1) / 2);
  for (int y = 0; y < p->h; y++) {
    uint8_t *up = rows + (y & 1) * 512, *row = rows + ((y + 1) & 1) * 512;
    for (int x = 0; x < w; x++, at++) {
      unsigned left = x ? row[x - 1] : y ? up[0] : 0, above = y ? up[x] : 0;
      uint16_t *pr = prob + (left * 16 + above) * 16;
      unsigned node = 1;
      for (int b = 0; b < 4; b++) {
        uint32_t q = pr[node], bound = (c.range >> 11) * q;
        if (c.code < bound) {
          c.range = bound, pr[node] = (uint16_t)(q + ((2048 - q) >> 4)), node <<= 1;
        } else {
          c.code -= bound, c.range -= bound, pr[node] = (uint16_t)(q - (q >> 4)), node = node << 1 | 1;
        }
        if (c.range < (1u << 24)) c.range <<= 8, c.code = c.code << 8 | next_byte(&c);
      }
      row[x] = (uint8_t)(node - 16);
      out[at >> 1] |= (uint8_t)((node - 16) << ((at & 1) * 4));
    }
  }
  return true;
}

const uint8_t *res_pic_pixels(const Pic *p) {
  static const Pic *pics;   /* (the table: its place found once, this is called for every picture drawn) */
  if (!pics) pics = res_pic(0);
  uint32_t i = (uint32_t)(p - pics);
  if (!cached[i]) {
    uint32_t need = (((uint32_t)p->w * p->h + 1) / 2 + 3) & ~3u;
    if (need > PIC_CACHE) return 0;
    if (cache_used + need > PIC_CACHE) res_forget();
    if (!read_back(p, cache + cache_used)) return 0;
    cached[i] = (uint16_t)(cache_used / 4 + 1);
    cache_used += need;
  }
  return cache + 4 * (cached[i] - 1u);
}
void res_warm(int pic) { res_pic_pixels(res_pic(pic)); }
const Background *res_background(int theme) { return (const Background *)res_section(D_BACKGROUNDS, 0) + theme; }

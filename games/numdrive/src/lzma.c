/* Raw LZMA decoder (after the LZMA SDK's LzmaSpec), for lc=0, lp=0, pb=0: one literal coder, one position
 * state. Small and one-shot: the output buffer is the dictionary. */
#include "lzma.h"

enum {
  P_MATCH = 0, P_REP = 12, P_REPG0 = 24, P_REPG1 = 36, P_REPG2 = 48, P_REP0LONG = 60,
  P_SLOT = 72,           /* 4 x 64 */
  P_SPEC = 328,          /* 115 */
  P_ALIGN = 443,         /* 16 */
  P_LEN = 459,           /* choice, choice2, low 8, mid 8, high 256 */
  P_REPLEN = 733,
  P_LIT = 1007           /* 0x300 */
};

typedef struct {
  const uint8_t *src, *end;
  uint32_t range, code;
  uint16_t *p;
} Rc;

static inline uint32_t rc_byte(Rc *r) { return r->src < r->end ? *r->src++ : 0; }

static unsigned bit(Rc *r, unsigned i) {
  uint16_t *pr = r->p + i;
  uint32_t bound = (r->range >> 11) * *pr;
  unsigned b;
  if (r->code < bound) {
    *pr += (2048 - *pr) >> 5;
    r->range = bound;
    b = 0;
  } else {
    *pr -= *pr >> 5;
    r->code -= bound;
    r->range -= bound;
    b = 1;
  }
  if (r->range < (1u << 24)) {
    r->range <<= 8;
    r->code = r->code << 8 | rc_byte(r);
  }
  return b;
}

static unsigned tree(Rc *r, unsigned base, int nbits) {
  unsigned m = 1;
  for (int i = 0; i < nbits; i++) m = (m << 1) + bit(r, base + m);
  return m - (1u << nbits);
}

static unsigned rtree(Rc *r, unsigned base, int nbits) {
  unsigned m = 1, s = 0;
  for (int i = 0; i < nbits; i++) {
    unsigned b = bit(r, base + m);
    m = (m << 1) + b;
    s |= b << i;
  }
  return s;
}

static unsigned length(Rc *r, unsigned base) {
  if (!bit(r, base)) return tree(r, base + 2, 3);
  if (!bit(r, base + 1)) return 8 + tree(r, base + 10, 3);
  return 16 + tree(r, base + 18, 8);
}

int lzma_decode(const uint8_t *src, uint32_t srclen, uint8_t *dst, uint32_t dstlen, uint16_t *probs) {
  Rc r = {src, src + srclen, 0xFFFFFFFFu, 0, probs};
  for (int i = 0; i < LZMA_PROBS; i++) probs[i] = 1024;
  if (rc_byte(&r) != 0) return -1;
  for (int i = 0; i < 4; i++) r.code = r.code << 8 | rc_byte(&r);
  uint32_t pos = 0, rep0 = 0, rep1 = 0, rep2 = 0, rep3 = 0;
  unsigned state = 0;
  while (pos < dstlen) {
    if (!bit(&r, P_MATCH + state)) {
      unsigned s = 1;
      if (state >= 7 && pos > rep0) {
        unsigned mb = dst[pos - rep0 - 1];
        do {
          unsigned m = (mb >> 7) & 1, b;
          mb <<= 1;
          b = bit(&r, P_LIT + ((1 + m) << 8) + s);
          s = (s << 1) | b;
          if (m != b) break;
        } while (s < 0x100);
      }
      while (s < 0x100) s = (s << 1) | bit(&r, P_LIT + s);
      dst[pos++] = (uint8_t)s;
      state = state < 4 ? 0 : state < 10 ? state - 3 : state - 6;
      continue;
    }
    unsigned len;
    if (bit(&r, P_REP + state)) {
      if (!pos) return -1;
      if (!bit(&r, P_REPG0 + state)) {
        if (!bit(&r, P_REP0LONG + state)) {
          state = state < 7 ? 9 : 11;
          dst[pos] = dst[pos - rep0 - 1];
          pos++;
          continue;
        }
      } else {
        uint32_t d;
        if (!bit(&r, P_REPG1 + state)) {
          d = rep1;
        } else {
          if (!bit(&r, P_REPG2 + state)) {
            d = rep2;
          } else {
            d = rep3;
            rep3 = rep2;
          }
          rep2 = rep1;
        }
        rep1 = rep0;
        rep0 = d;
      }
      len = length(&r, P_REPLEN);
      state = state < 7 ? 8 : 11;
    } else {
      rep3 = rep2;
      rep2 = rep1;
      rep1 = rep0;
      len = length(&r, P_LEN);
      state = state < 7 ? 7 : 10;
      unsigned slot = tree(&r, P_SLOT + ((len < 3 ? len : 3) << 6), 6);
      if (slot < 4) {
        rep0 = slot;
      } else {
        int nd = (int)(slot >> 1) - 1;
        uint32_t d = (2 | (slot & 1)) << nd;
        if (slot < 14) {
          d += rtree(&r, P_SPEC + d - slot, nd);
        } else {
          for (int i = 0; i < nd - 4; i++) { /* direct bits */
            r.range >>= 1;
            uint32_t t = r.code >= r.range;
            if (t) r.code -= r.range;
            d += t << (nd - 5 - i + 4);
            if (r.range < (1u << 24)) {
              r.range <<= 8;
              r.code = r.code << 8 | rc_byte(&r);
            }
          }
          d += rtree(&r, P_ALIGN, 4);
        }
        rep0 = d;
      }
      if (rep0 == 0xFFFFFFFFu) break; /* end marker */
    }
    if (rep0 >= pos) return -1;
    len += 2;
    if (len > dstlen - pos) len = dstlen - pos;
    const uint8_t *from = dst + pos - rep0 - 1;
    for (unsigned i = 0; i < len; i++) dst[pos + i] = from[i];
    pos += len;
  }
  return (int)pos;
}

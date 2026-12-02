/* Unpacks what games/common/np_px.py packs: pictures of colour indices (and a few plain bytes) coded with a binary
 * range coder (LZMA's) and a model of each pixel from its neighbours. See np_px.py for the model.
 *
 *   np_px m;  uint16_t probs[NP_PX_PROBS(maxbits, litbits)];
 *   np_px_begin(&m, src, len, probs, maxbits, litbits, init, warm);   init: NULL, or the trained 8-bit probabilities
 *   np_px_image(&m, w, h, bits, rows, emit, ctx);    emit(ctx, y, row) gets each row's w indices
 *   np_px_unpack(&m, dst, cap, rows, rowcap);         a stream of plain bytes and pictures, written packed into dst
 *
 * `rows`: 3 * (w + 3) bytes of scratch. Include in one file. */
#ifndef NP_PX_H
#define NP_PX_H
#include <stdint.h>
#include <string.h>

#define NP_PX_FLAGS (4 * 64 * 6)
#define NP_PX_PROBS(maxbits, litbits) (NP_PX_FLAGS + ((1 << (litbits)) << (maxbits)) + 256)

typedef struct {
  const uint8_t *p, *end;
  uint32_t range, code;
  uint16_t *flag, *lit, *byte;
  uint8_t maxbits, litbits;
} np_px;

static inline uint32_t np_px_in(np_px *m) { return m->p < m->end ? *m->p++ : 0; }

static inline unsigned np_px_bit(np_px *m, uint16_t *pp) {
  unsigned v = *pp, p = v >> 4, c = v & 15;
  uint32_t bound = (m->range >> 12) * p;
  unsigned b;
  if (m->code < bound) {
    m->range = bound;
    p += (4096 - p) >> (c + 1);
    b = 0;
  } else {
    m->code -= bound;
    m->range -= bound;
    p -= p >> (c + 1);
    b = 1;
  }
  *pp = (uint16_t)(p << 4 | (c < 3 ? c + 1 : 3));
  while (m->range < (1u << 24)) m->range <<= 8, m->code = m->code << 8 | np_px_in(m);
  return b;
}

__attribute__((unused)) static void np_px_begin(np_px *m, const uint8_t *src, uint32_t len, uint16_t *probs, int maxbits,
                                                int litbits, const uint8_t *init, int warm) {
  m->p = src, m->end = src + len, m->range = 0xFFFFFFFFu, m->code = 0;
  for (int i = 0; i < 4; i++) m->code = m->code << 8 | np_px_in(m);
  m->maxbits = (uint8_t)maxbits, m->litbits = (uint8_t)litbits;
  int n = NP_PX_FLAGS + ((1 << litbits) << maxbits);
  m->flag = probs, m->lit = probs + NP_PX_FLAGS, m->byte = probs + n;
  for (int i = 0; i < n; i++) probs[i] = (uint16_t)(init ? (init[i] * 16 + 8) << 4 | warm : 2048 << 4);
  for (int i = 0; i < 256; i++) m->byte[i] = 2048 << 4;
}

static unsigned np_px_byte(np_px *m) {
  unsigned node = 1;
  while (node < 256) node = node * 2 + np_px_bit(m, &m->byte[node]);
  return node - 256;
}

typedef void (*np_px_emit)(void *ctx, int y, const uint8_t *row);

/* one bit with the coder's state in locals (rng, code, in, end): np_px_image()'s, as np_px_bit() */
#define NP_PX_BIT(pp, out)                                                                                             \
  do {                                                                                                                 \
    uint16_t *pp_ = (pp);                                                                                              \
    unsigned v_ = *pp_, p_ = v_ >> 4, c_ = v_ & 15;                                                                    \
    uint32_t bound_ = (rng >> 12) * p_;                                                                                \
    if (code < bound_) {                                                                                               \
      rng = bound_, p_ += (4096 - p_) >> (c_ + 1), (out) = 0;                                                          \
    } else {                                                                                                           \
      code -= bound_, rng -= bound_, p_ -= p_ >> (c_ + 1), (out) = 1;                                                  \
    }                                                                                                                  \
    *pp_ = (uint16_t)(p_ << 4 | (c_ < 3 ? c_ + 1 : 3));                                                                \
    while (rng < (1u << 24)) rng <<= 8, code = code << 8 | (in < end ? *in++ : 0);                                     \
  } while (0)

/* a pixel that isn't its left neighbour's colour: the other candidates, else its colour bit by bit; q points at it
 * (qu, quu at the pixels above it); the coder's state in m. Returns the colour, *prev the next pixel's context */
static __attribute__((noinline)) unsigned np_px_other(np_px *m, const uint8_t *q, const uint8_t *qu,
                                                      const uint8_t *quu, unsigned *prev, int bits, int lsh) {
  uint32_t rng = m->range, code = m->code;
  const uint8_t *in = m->p, *end = m->end;
  unsigned n0 = q[-1], n1 = qu[0], n2 = qu[-1], n3 = qu[1], n4 = q[-2], n5 = quu[0];
  const unsigned nb[6] = {n0, n1, n2, n3, n4, n5};
  unsigned seen[4] = {n0}, ns = 1, b, v = 0;
  int hit = -1;
  for (int j = 1; j < 6; j++) {
    unsigned c = nb[j], k = 0;
    while (k < ns && seen[k] != c) k++;
    if (k < ns) continue;
    unsigned pat = (n0 == c) | (n1 == c) << 1 | (n2 == c) << 2 | (n3 == c) << 3 | (n4 == c) << 4 | (n5 == c) << 5;
    NP_PX_BIT(&m->flag[(ns * 64 + pat) * 6 + *prev], b);
    if (!b) {
      v = c, hit = (int)ns;
      break;
    }
    seen[ns++] = c;
    if (ns == 4) break;
  }
  if (hit < 0) {
    uint16_t *lit = m->lit + ((n0 >> lsh) << m->maxbits);
    unsigned node = 1;
    for (int i = 0; i < bits; i++) {
      NP_PX_BIT(&lit[node], b);
      node = node * 2 + b;
    }
    v = node - (1u << bits);
    *prev = 5;
  } else {
    *prev = (unsigned)hit + 1;
  }
  m->range = rng, m->code = code, m->p = in;
  return v;
}

/* w x h indices of `bits` bits, a row at a time */
__attribute__((unused)) static void np_px_image(np_px *m, int w, int h, int bits, uint8_t *rows, np_px_emit emit,
                                                void *ctx) {
  int stride = w + 3, lsh = bits > m->litbits ? bits - m->litbits : 0;
  memset(rows, 0, 3 * (size_t)stride);
  uint8_t *uu = rows, *u = rows + stride, *r = rows + 2 * stride;
  uint16_t *flag = m->flag;
  for (int y = 0; y < h; y++) {
    unsigned prev = 0;
    uint8_t *q = r + 2, *qe = q + w;
    const uint8_t *qu = u + 2, *quu = uu + 2;
    uint32_t rng = m->range, code = m->code;
    const uint8_t *in = m->p, *end = m->end;
    for (; q < qe; q++, qu++, quu++) {
      /* (the first candidate, L, the most likely by far) */
      unsigned n0 = q[-1];
      unsigned pat = 1 | (qu[0] == n0) << 1 | (qu[-1] == n0) << 2 | (qu[1] == n0) << 3 | (q[-2] == n0) << 4 |
                     (quu[0] == n0) << 5;
      uint16_t *pp = &flag[pat * 6 + prev];
      unsigned v = *pp, p = v >> 4, c = v & 15;
      uint32_t bound = (rng >> 12) * p;
      v = c < 3 ? c + 1 : 3;
      if (code < bound) {
        rng = bound;
        *pp = (uint16_t)((p + ((4096 - p) >> (c + 1))) << 4 | v);
        while (rng < (1u << 24)) rng <<= 8, code = code << 8 | (in < end ? *in++ : 0);
        *q = (uint8_t)n0, prev = 1;
      } else {
        code -= bound, rng -= bound;
        *pp = (uint16_t)((p - (p >> (c + 1))) << 4 | v);
        while (rng < (1u << 24)) rng <<= 8, code = code << 8 | (in < end ? *in++ : 0);
        m->range = rng, m->code = code, m->p = in;
        *q = (uint8_t)np_px_other(m, q, qu, quu, &prev, bits, lsh);
        rng = m->range, code = m->code, in = m->p;
      }
    }
    m->range = rng, m->code = code, m->p = in;
    emit(ctx, y, r + 2);
    uint8_t *t = uu;
    uu = u, u = r, r = t;
  }
}

/* the pixels of a picture of np_px_unpack(), packed */
typedef struct {
  uint8_t *dst, *end;
  uint8_t bpp, msb, rows, fill;
  uint32_t acc;
  int w;
} np_px_put;

static void np_px_pack_row(void *ctx, int y, const uint8_t *row) {
  (void)y;
  np_px_put *o = (np_px_put *)ctx;
  unsigned bpp = o->bpp, per = 8u / bpp, fill = o->fill;
  uint32_t acc = o->acc;
  uint8_t *d = o->dst, *end = o->end;
  int w = o->w;
  if (bpp == 8) {   /* (a byte a pixel) */
    for (int x = 0; x < w; x++, d++)
      if (d < end) *d = row[x];
  } else if (o->msb) {   /* (acc: the pixels so far, the first one highest) */
    for (int x = 0; x < w; x++) {
      acc = acc << bpp | row[x];
      if (++fill == per) {
        if (d < end) *d = (uint8_t)acc;
        d++, acc = 0, fill = 0;
      }
    }
    if (o->rows && fill) {
      if (d < end) *d = (uint8_t)(acc << (bpp * (per - fill)));
      d++, acc = 0, fill = 0;
    }
  } else {
    for (int x = 0; x < w; x++) {
      acc |= (uint32_t)row[x] << (bpp * fill);
      if (++fill == per) {
        if (d < end) *d = (uint8_t)acc;
        d++, acc = 0, fill = 0;
      }
    }
    if (o->rows && fill) {
      if (d < end) *d = (uint8_t)acc;
      d++, acc = 0, fill = 0;
    }
  }
  o->dst = d, o->acc = acc, o->fill = (uint8_t)fill;
}

/* plain bytes and pictures into dst (cap bytes at most); returns the bytes it holds, or -1 if they don't fit or a
 * picture is wider than rowcap (its rows: 3 * (rowcap + 3) bytes) */
__attribute__((unused)) static int32_t np_px_unpack(np_px *m, uint8_t *dst, uint32_t cap, uint8_t *rows, int rowcap) {
  uint8_t *o = dst, *end = dst + cap;
  for (;;) {
    unsigned kind = np_px_byte(m);
    if (kind == 1) {
      unsigned n = np_px_byte(m);
      n |= np_px_byte(m) << 8;
      if (n > (uint32_t)(end - o)) return -1;
      for (unsigned i = 0; i < n; i++) *o++ = (uint8_t)np_px_byte(m);
    } else if (kind == 2) {
      unsigned w = np_px_byte(m);
      w |= np_px_byte(m) << 8;
      unsigned h = np_px_byte(m);
      h |= np_px_byte(m) << 8;
      unsigned f = np_px_byte(m), bits = f & 15;
      if ((int)w > rowcap || !bits || bits > m->maxbits) return -1;
      np_px_put put = {o, end, (uint8_t)(1 << (f >> 4 & 3)), (uint8_t)(f >> 6 & 1), (uint8_t)(f >> 7), 0, 0, (int)w};
      np_px_image(m, (int)w, (int)h, (int)bits, rows, np_px_pack_row, &put);
      if (put.fill) {   /* (the last pixels of pictures not in whole rows) */
        if (put.dst < end) *put.dst = (uint8_t)(put.msb ? put.acc << (put.bpp * (8 / put.bpp - put.fill)) : put.acc);
        put.dst++;
      }
      if (put.dst > end) return -1;
      o = put.dst;
    } else {
      return (int32_t)(o - dst);
    }
  }
}
#endif

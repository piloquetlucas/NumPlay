/* A small raw DEFLATE (RFC 1951) decoder, for pictures packed when the game is built (with zopfli: a
 * third of what games/common/np_lz.h's LZ77 takes for Chrome Dino's sprite sheet). Its data is the
 * game's own, so it checks only what keeps it inside its buffers. Huffman codes of up to 9 bits are
 * decoded with one table lookup, longer ones bit by bit; the tables (np_inflate_t, 3.3 KB) are memory
 * the caller lends, a buffer it doesn't use yet.
 *
 * Include in one file. */
#ifndef NP_INFLATE_H
#define NP_INFLATE_H
#include <stdint.h>

typedef struct {
  uint16_t fast[512]; /* (length << 9) | symbol for codes of up to 9 bits, 0 otherwise */
  uint16_t count[16];
  uint16_t symbol[288];
} np_huff_t;
typedef struct {
  np_huff_t lit, dist;
} np_inflate_t;

typedef struct {
  const uint8_t *in, *end;
  uint32_t bits;
  int nbits;
  uint8_t *out;
  uint32_t n, cap;
} np_zs_t;

static uint32_t np_z_take(np_zs_t *z, int k) {
  while (z->nbits < k) {
    z->bits |= (uint32_t)(z->in < z->end ? *z->in++ : 0) << z->nbits;
    z->nbits += 8;
  }
  uint32_t v = z->bits & ((1u << k) - 1);
  z->bits >>= k;
  z->nbits -= k;
  return v;
}

static void np_z_build(np_huff_t *h, const uint8_t *len, int n) {
  uint16_t offs[16], next[16];
  for (int i = 0; i < 16; i++) h->count[i] = 0;
  for (int i = 0; i < 512; i++) h->fast[i] = 0;
  for (int i = 0; i < n; i++) h->count[len[i]]++;
  h->count[0] = 0;
  offs[1] = 0;
  for (int l = 1; l < 15; l++) offs[l + 1] = (uint16_t)(offs[l] + h->count[l]);
  for (int i = 0; i < n; i++)
    if (len[i]) h->symbol[offs[len[i]]++] = (uint16_t)i;
  /* canonical codes, bit-reversed for the fast table */
  int code = 0;
  for (int l = 1; l < 16; l++) {
    code = (code + (l > 1 ? h->count[l - 1] : 0)) << 1;
    next[l] = (uint16_t)code;
  }
  for (int i = 0; i < n; i++) {
    int l = len[i];
    if (!l) continue;
    int c = next[l]++;
    if (l > 9) continue;
    int rev = 0;
    for (int b = 0; b < l; b++) rev |= ((c >> b) & 1) << (l - 1 - b);
    for (int k = rev; k < 512; k += 1 << l) h->fast[k] = (uint16_t)(l << 9 | i);
  }
}

static int np_z_decode(np_zs_t *z, const np_huff_t *h) {
  while (z->nbits < 9) z->bits |= (uint32_t)(z->in < z->end ? *z->in++ : 0) << z->nbits, z->nbits += 8;
  uint16_t e = h->fast[z->bits & 511];
  if (e) {
    z->bits >>= e >> 9;
    z->nbits -= e >> 9;
    return e & 511;
  }
  int code = 0, first = 0, index = 0;
  for (int l = 1; l < 16; l++) {
    code |= (int)np_z_take(z, 1);
    int count = h->count[l];
    if (code - count < first) return h->symbol[index + (code - first)];
    index += count;
    first = (first + count) << 1;
    code <<= 1;
  }
  return 0;
}

/* (base, extra bits) of the lengths 257..285 and the distances 0..29, worked out from their pattern */
static uint32_t np_z_extra(np_zs_t *z, int sym, int dist) {
  int e = dist ? (sym < 4 ? 0 : (sym >> 1) - 1) : (sym < 8 || sym == 28 ? 0 : (sym >> 2) - 1);
  uint32_t base;
  if (dist) base = sym < 4 ? (uint32_t)sym + 1 : ((2u + (sym & 1)) << e) + 1;
  else base = sym == 28 ? 258 : sym < 8 ? (uint32_t)sym + 3 : ((4u + (sym & 3)) << e) + 3;
  return base + (e ? np_z_take(z, e) : 0);
}

/* Unpacks `len` bytes of raw DEFLATE into out (cap bytes at most); returns the size unpacked. */
__attribute__((unused)) static uint32_t np_inflate(uint8_t *out, uint32_t cap, const uint8_t *in, uint32_t len,
                                                   np_inflate_t *t) {
  static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  np_zs_t z = {in, in + len, 0, 0, out, 0, cap};
  uint8_t lengths[320];
  int last;
  do {
    last = (int)np_z_take(&z, 1);
    int type = (int)np_z_take(&z, 2);
    if (type == 0) { /* stored */
      z.bits = 0, z.nbits = 0;
      unsigned n = z.in[0] | (unsigned)z.in[1] << 8;
      z.in += 4;
      while (n-- && z.n < z.cap) z.out[z.n++] = *z.in++;
      continue;
    }
    int nlen = 288, ndist = 30, i = 0;
    if (type == 1) { /* the fixed codes */
      for (; i < 288; i++) lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
      for (; i < 318; i++) lengths[i] = 5;
    } else { /* their own codes */
      nlen = (int)np_z_take(&z, 5) + 257, ndist = (int)np_z_take(&z, 5) + 1;
      int ncode = (int)np_z_take(&z, 4) + 4;
      for (int k = 0; k < 19; k++) lengths[order[k]] = k < ncode ? (uint8_t)np_z_take(&z, 3) : 0;
      np_z_build(&t->lit, lengths, 19);
      while (i < nlen + ndist) {
        int sym = np_z_decode(&z, &t->lit), rep = 1, val = sym;
        if (sym == 16) rep = 3 + (int)np_z_take(&z, 2), val = i ? lengths[i - 1] : 0;
        else if (sym == 17) rep = 3 + (int)np_z_take(&z, 3), val = 0;
        else if (sym == 18) rep = 11 + (int)np_z_take(&z, 7), val = 0;
        while (rep-- && i < nlen + ndist) lengths[i++] = (uint8_t)val;
      }
    }
    np_z_build(&t->lit, lengths, nlen);
    np_z_build(&t->dist, lengths + nlen, ndist);
    for (;;) {
      int sym = np_z_decode(&z, &t->lit);
      if (sym < 256) {
        if (z.n < z.cap) z.out[z.n++] = (uint8_t)sym;
      } else if (sym == 256) {
        break;
      } else {
        uint32_t n = np_z_extra(&z, sym - 257, 0), back = np_z_extra(&z, np_z_decode(&z, &t->dist), 1);
        if (back > z.n) return z.n;
        for (; n && z.n < z.cap; n--, z.n++) z.out[z.n] = z.out[z.n - back];
      }
    }
  } while (!last && z.in < z.end);
  return z.n;
}
#endif

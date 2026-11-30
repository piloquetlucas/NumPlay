/* src/lzma.c on its own (host/check.py builds it with AddressSanitizer): every chunk of the pack decodes to
 * its full size, and damaged chunks (bytes changed, cut short) or a buffer too small never read or write out of
 * bounds: they decode to something or fail (-1).
 *     test_lzma ../src/pack.bin */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/lzma.h"

static uint32_t rd(const uint8_t *p, int n) {
  uint32_t v = 0;
  for (int i = n - 1; i >= 0; i--) v = v << 8 | p[i];
  return v;
}

int main(int argc, char **argv) {
  FILE *f = fopen(argc > 1 ? argv[1] : "../src/pack.bin", "rb");
  if (!f) return 2;
  static uint8_t pack[1 << 20];
  size_t n = fread(pack, 1, sizeof pack, f);
  fclose(f);
  if (n < 8 || memcmp(pack, "NDM2", 4)) return 2;
  int nrec = (int)rd(pack + 4, 2), nch = (int)rd(pack + 6, 2);
  const uint8_t *coff = pack + 8, *tab = coff + 4 * (nch + 1);
  static uint16_t probs[LZMA_PROBS];
  int bad = 0;
  unsigned seed = 1;
  for (int c = 0; c < nch; c++) {
    uint32_t size = 0, a = rd(coff + 4 * c, 4), b = rd(coff + 4 * c + 4, 4);
    for (int r = 0; r < nrec; r++)
      if (tab[5 * r] == c && rd(tab + 5 * r + 1, 2) + rd(tab + 5 * r + 3, 2) > size)
        size = rd(tab + 5 * r + 1, 2) + rd(tab + 5 * r + 3, 2);
    /* exact-size heap buffers, so that AddressSanitizer sees any step outside them */
    uint8_t *src = malloc(b - a), *dst = malloc(size);
    memcpy(src, pack + a, b - a);
    if (lzma_decode(src, b - a, dst, size, probs) != (int)size) bad++, printf("chunk %d does not decode\n", c);
    for (int k = 0; k < 300; k++) {
      memcpy(src, pack + a, b - a);
      uint32_t len = b - a;
      for (int e = 0; e < 1 + k % 4; e++) {
        seed = seed * 1103515245u + 12345u;
        src[(seed >> 8) % len] ^= (uint8_t)(1 + (seed >> 20) % 255);
      }
      if (k % 3 == 1) len = 1 + (seed >> 4) % len;
      uint32_t out = k % 5 == 2 ? size / 2 + 1 : size;
      int r = lzma_decode(src, len, dst, out, probs);
      if (r > (int)out) bad++, printf("chunk %d damaged: %d bytes out of %u\n", c, r, out);
    }
    free(src);
    free(dst);
  }
  printf("%s: %d chunks, 300 damaged copies each\n", bad ? "FAIL" : "ok", nch);
  return bad != 0;
}

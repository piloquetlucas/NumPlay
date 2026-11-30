#ifndef LZMA_H
#define LZMA_H
#include <stdint.h>

/* Raw LZMA (LZMA1, no header) decoder for streams made with lc=0, lp=0, pb=0 (tools/shrink.py), one-shot
 * into a caller buffer that is also the dictionary. LZMA_PROBS: the uint16_t work area the caller lends. */
#define LZMA_PROBS 1775
int lzma_decode(const uint8_t *src, uint32_t srclen, uint8_t *dst, uint32_t dstlen, uint16_t *probs);

#endif

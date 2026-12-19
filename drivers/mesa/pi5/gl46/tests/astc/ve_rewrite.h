/*
 * Copyright 2026 Command OS contributors
 * SPDX-License-Identifier: MIT
 *
 * Rewrite an LDR void-extent ASTC block into an ordinary ASTC block of the
 * same constant colour, for hardware that mis-decodes void extents.
 *
 * The replacement block: block mode 0x51 (4x4 weight grid, 2-bit weights,
 * one plane: 32 weight bits, inside the legal 24..96), one partition, CEM 12
 * (LDR RGBA direct). That leaves 79 bits for 8 endpoint values, so they are
 * stored as plain 8-bit values (QUANT_256). Both endpoints of each channel
 * are the colour and every weight is zero, so every texel decodes to the
 * endpoint: e * 257 (linear) or the sRGB value e. The sums of both endpoint
 * triples are equal, so blue contraction does not apply.
 *
 * Linear: e = round(C / 257), the 8-bit rounding of the 16-bit colour.
 * sRGB (all four channels): the decoder uses the top 8 bits of a void-extent colour, and an
 * ordinary sRGB endpoint e expands to (e << 8) | 0x80, whose top byte is e.
 * The footprint does not change the encoding (every 2D footprint is at least
 * 4x4). Returns 1 if the block was rewritten.
 */
#ifndef UTIL_ASTC_VE_REWRITE_H
#define UTIL_ASTC_VE_REWRITE_H
#include <stdint.h>
#include <string.h>

static inline unsigned
util_astc_rewrite_ldr_void_extent(uint8_t *blk, unsigned bw, unsigned bh, unsigned srgb)
{
   (void)bw; (void)bh;
   /* Bits 0-8 0x1FC, bit 9 clear (LDR), bits 10-11 set: 2D LDR void extent. */
   if (((blk[0] | (blk[1] << 8)) & 0xfff) != 0xdfc)
      return 0;
   uint8_t e[4];
   for (int i = 0; i < 4; i++) {
      unsigned c = blk[8 + 2 * i] | (blk[9 + 2 * i] << 8);
      e[i] = srgb ? (uint8_t)(c >> 8) : (uint8_t)((c * 255u + 32767u) / 65535u);
   }
   uint8_t out[16];
   memset(out, 0, sizeof out);
   /* bits 0-10 block mode 0x51, 11-12 partitions-1 = 0, 13-16 CEM 12 */
   uint32_t head = 0x51u | (12u << 13);
   uint64_t lo = head;
   const uint8_t v[8] = {e[0], e[0], e[1], e[1], e[2], e[2], e[3], e[3]};
   unsigned bit = 17;
   uint64_t hi = 0;
   for (int i = 0; i < 8; i++, bit += 8) {
      uint64_t x = v[i];
      if (bit < 64) {
         lo |= x << bit;
         if (bit > 56)
            hi |= x >> (64 - bit);
      } else {
         hi |= x << (bit - 64);
      }
   }
   memcpy(out, &lo, 8);
   memcpy(out + 8, &hi, 8);
   memcpy(blk, out, 16);
   return 1;
}
#endif

// 'tran_high_t' for the generated transforms (txfm_gen.glsl).
// 8-bit: a plain int, as in libvpx builds without high bit depth (valid
// streams keep 8-bit intermediates in 16 bits, products in 30 bits).
// 10/12-bit: products need up to ~44 bits and V3D has no 64-bit integers, so
// a product x * c is kept exactly as hi * 2^14 + lo with hi = (x >> 14) * c,
// lo = (x & 16383) * c. Sums add the parts; dct_const_round_shift() is then
// hi + ((lo + 8192) >> 14), which equals libvpx's 64-bit result exactly.
// SPDX-License-Identifier: BSD-3-Clause
#ifdef HBD
#define TH ivec2
TH THM(int x, int c) { return ivec2((x >> 14) * c, (x & 16383) * c); }
int THRS(TH a) { return a.x + ((a.y + 8192) >> 14); }
TH THI(int x) { return ivec2(x >> 14, x & 16383); }
int THV(TH a) { return a.x * 16384 + a.y; }
#else
#define TH int
int THM(int x, int c) { return x * c; }
int THRS(int a) { return (a + 8192) >> 14; }
int THI(int x) { return x; }
int THV(int a) { return a; }
#endif

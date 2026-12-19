// h264gpu: residual reconstruction (dequantisation, DC transforms, 4x4 and
// 8x8 inverse transforms) for one macroblock, 64 invocations, into shared
// memory. Included by inter.comp and intra.comp.
// SPDX-License-Identifier: LGPL-2.1-or-later

shared int res[384];   // luma 16x16 raster, then Cb 8x8, Cr 8x8
shared int tmp[384];   // first-pass results, FFmpeg storage order
shared int dcv[24];    // luma DC (16), Cb DC (4), Cr DC (4)

// Coefficient layout per macroblock (int16): luma 0..255 in FFmpeg block
// storage, luma DC 256..271, Cb 272..335, Cr 336..399.
const uint C_LDC = 256u, C_CB = 272u, C_CR = 336u;

void resid_clear(uint t) {
  for (uint i = t; i < 384u; i += 64u) res[i] = 0;
}

// FFmpeg ff_h264_luma_dc_dequant_idct; one invocation.
void luma_dc(uint coff, uint qmul) {
  int temp[16];
  for (int i = 0; i < 4; i++) {
    int i0 = coef(coff, C_LDC + uint(4 * i + 0)), i1 = coef(coff, C_LDC + uint(4 * i + 1));
    int i2 = coef(coff, C_LDC + uint(4 * i + 2)), i3 = coef(coff, C_LDC + uint(4 * i + 3));
    int z0 = i0 + i1, z1 = i0 - i1, z2 = i2 - i3, z3 = i2 + i3;
    temp[4 * i + 0] = z0 + z3;
    temp[4 * i + 1] = z0 - z3;
    temp[4 * i + 2] = z1 - z2;
    temp[4 * i + 3] = z1 + z2;
  }
  const int xo[4] = int[4](0, 2, 8, 10);
  for (int i = 0; i < 4; i++) {
    int z0 = temp[0 + i] + temp[8 + i];
    int z1 = temp[0 + i] - temp[8 + i];
    int z2 = temp[4 + i] - temp[12 + i];
    int z3 = temp[4 + i] + temp[12 + i];
    int q = int(qmul);
    dcv[xo[i] + 0] = s16(((z0 + z3) * q + 128) >> 8);
    dcv[xo[i] + 1] = s16(((z1 + z2) * q + 128) >> 8);
    dcv[xo[i] + 4] = s16(((z1 - z2) * q + 128) >> 8);
    dcv[xo[i] + 5] = s16(((z0 - z3) * q + 128) >> 8);
  }
}

// FFmpeg ff_h264_chroma_dc_dequant_idct (4:2:0); one invocation per plane.
void chroma_dc(uint coff, uint c, uint qmul) {
  uint base = c == 0u ? C_CB : C_CR;
  int a = coef(coff, base + 0u), b = coef(coff, base + 16u);
  int cc = coef(coff, base + 32u), d = coef(coff, base + 48u);
  int e = a - b;
  a = a + b;
  b = cc - d;
  cc = cc + d;
  int q = int(qmul);
  dcv[16u + 4u * c + 0u] = s16(((a + cc) * q) >> 7);
  dcv[16u + 4u * c + 1u] = s16(((e + b) * q) >> 7);
  dcv[16u + 4u * c + 2u] = s16(((a - cc) * q) >> 7);
  dcv[16u + 4u * c + 3u] = s16(((e - b) * q) >> 7);
}

// 16 luma 4x4 blocks. use_dc: Intra16x16 (position 0 from dcv).
// Call from all 64 invocations; contains barriers.
void resid_luma4x4(uint t, uint coff, uint dset, uint list, uint qp, bool use_dc) {
  uint i = t >> 2, j = t & 3u;
  int c[4];
  for (uint k = 0u; k < 4u; k++) {
    uint s = j + 4u * k;
    int v;
    if (s == 0u && use_dc)
      v = dcv[i];
    else
      v = deq(coef(coff, 16u * i + s), dq4(dset, list, qp, s));
    if (s == 0u) v = s16(v + 32);
    c[k] = v;
  }
  int o0, o1, o2, o3;
  idct4_1d(c[0], c[1], c[2], c[3], o0, o1, o2, o3);
  tmp[16u * i + j + 0u] = s16(o0);
  tmp[16u * i + j + 4u] = s16(o1);
  tmp[16u * i + j + 8u] = s16(o2);
  tmp[16u * i + j + 12u] = s16(o3);
  barrier();
  uint r = j;
  idct4_1d(tmp[16u * i + 4u * r + 0u], tmp[16u * i + 4u * r + 1u], tmp[16u * i + 4u * r + 2u],
           tmp[16u * i + 4u * r + 3u], o0, o1, o2, o3);
  ivec2 p = blk4_pos(i);
  uint base = uint(p.y) * 16u + uint(p.x) + r;
  res[base + 0u] = o0 >> 6;
  res[base + 16u] = o1 >> 6;
  res[base + 32u] = o2 >> 6;
  res[base + 48u] = o3 >> 6;
  barrier();
}

// 4 luma 8x8 blocks. Call from all 64 invocations; contains barriers.
void resid_luma8x8(uint t, uint coff, uint dset, uint list, uint qp) {
  if (t < 32u) {
    uint b = t >> 3, j = t & 7u;
    int c[8];
    for (uint k = 0u; k < 8u; k++) {
      uint s = j + 8u * k;
      int v = deq(coef(coff, 64u * b + s), dq8(dset, list, qp, s));
      if (s == 0u) v = s16(v + 32);
      c[k] = v;
    }
    int o[8];
    idct8_1d(c, o);
    for (uint k = 0u; k < 8u; k++) tmp[64u * b + j + 8u * k] = s16(o[k]);
  }
  barrier();
  if (t < 32u) {
    uint b = t >> 3, r = t & 7u;
    int c[8];
    for (uint k = 0u; k < 8u; k++) c[k] = tmp[64u * b + 8u * r + k];
    int o[8];
    idct8_1d(c, o);
    uint base = (b >> 1) * 128u + (b & 1u) * 8u + r;
    for (uint k = 0u; k < 8u; k++) res[base + 16u * k] = o[k] >> 6;
  }
  barrier();
}

// Chroma: both DCs, then 8 4x4 blocks. Call from all 64 invocations.
void resid_chroma(uint t, uint coff, uint dset, bool intra, uint cqp0, uint cqp1) {
  if (t < 2u) {
    uint qp = t == 0u ? cqp0 : cqp1;
    chroma_dc(coff, t, dq4(dset, (intra ? 1u : 4u) + t, qp, 0u));
  }
  barrier();
  if (t < 32u) {
    uint blk = t >> 2, j = t & 3u;   // blk 0..3 Cb, 4..7 Cr
    uint c = blk >> 2;
    uint base = (c == 0u ? C_CB : C_CR) + 16u * (blk & 3u);
    uint qp = c == 0u ? cqp0 : cqp1;
    uint list = (intra ? 1u : 4u) + c;
    int v[4];
    for (uint k = 0u; k < 4u; k++) {
      uint s = j + 4u * k;
      int x = s == 0u ? dcv[16u + blk] : deq(coef(coff, base + s), dq4(dset, list, qp, s));
      if (s == 0u) x = s16(x + 32);
      v[k] = x;
    }
    int o0, o1, o2, o3;
    idct4_1d(v[0], v[1], v[2], v[3], o0, o1, o2, o3);
    uint tb = 256u + 16u * blk;
    tmp[tb + j + 0u] = s16(o0);
    tmp[tb + j + 4u] = s16(o1);
    tmp[tb + j + 8u] = s16(o2);
    tmp[tb + j + 12u] = s16(o3);
  }
  barrier();
  if (t < 32u) {
    uint blk = t >> 2, r = t & 3u;
    uint tb = 256u + 16u * blk;
    int o0, o1, o2, o3;
    idct4_1d(tmp[tb + 4u * r + 0u], tmp[tb + 4u * r + 1u], tmp[tb + 4u * r + 2u], tmp[tb + 4u * r + 3u],
             o0, o1, o2, o3);
    uint c = blk >> 2, b = blk & 3u;
    uint base = 256u + 64u * c + (b >> 1) * 32u + (b & 1u) * 4u + r;
    res[base + 0u] = o0 >> 6;
    res[base + 8u] = o1 >> 6;
    res[base + 16u] = o2 >> 6;
    res[base + 24u] = o3 >> 6;
  }
  barrier();
}

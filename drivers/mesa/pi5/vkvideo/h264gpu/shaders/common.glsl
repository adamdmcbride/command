// h264gpu shared shader definitions: buffer layout, push constants, sample
// access and the H.264 inverse transforms. 8-bit 4:2:0.
//
// The arithmetic follows the H.264 specification; the FFmpeg C reference
// (libavcodec h264idct_template.c, h264pred_template.c, h264qpel_template.c,
// h264dsp_template.c) was used to check every rounding and storage order.
// Coefficient blocks use FFmpeg's transposed storage (see h264gpu README).
// SPDX-License-Identifier: LGPL-2.1-or-later

#extension GL_EXT_control_flow_attributes : enable

// Every buffer is an array of 32-bit words.
layout(set = 0, binding = 0) coherent buffer Pool { uint pool[]; };   // decoded pictures
layout(set = 0, binding = 1) readonly buffer Mbs { uint mbrec[]; };   // MB_WORDS per macroblock
layout(set = 0, binding = 2) readonly buffer Coefs { uint coefw[]; }; // int16 pairs
layout(set = 0, binding = 3) readonly buffer Slices { uint slicew[]; };
layout(set = 0, binding = 4) readonly buffer Lists { uint listw[]; };
layout(set = 0, binding = 5) readonly buffer Edges { uint edgew[]; };
layout(set = 0, binding = 6) readonly buffer Dq { uint dqw[]; };

layout(push_constant) uniform Push {
  uint list_off;      // first entry of this dispatch in listw
  uint cur_y, cur_cb, cur_cr;  // word offsets of the current picture's planes
  uint ystride, cstride;       // words per row of the current picture (doubled for fields)
  uint mbw, mbh;               // picture size in macroblocks
  uint slot_words;             // words per pool slot
  uint frame_ystride, frame_cstride;  // words per row of a frame
  uint cb_off, cr_off;         // plane offsets inside a slot
  uint ref_w, ref_h;           // luma size of a reference frame/field, for clamping
  uint flags;                  // bit 0 field picture, 1 bottom field, 2 MBAFF, 3 monochrome (4:0:0)
} pc;

const uint MB_WORDS = 48u;
const uint COEF_WORDS = 200u;   // luma 256, luma DC 16, Cb 64, Cr 64 int16

// MB record words (see src/h264vk/recon.cpp)
const uint MBF_INTRA4x4 = 1u, MBF_INTRA16x16 = 2u, MBF_PCM = 4u, MBF_INTER = 8u, MBF_8x8DCT = 16u;
const uint MBF_FIELD = 32u;
bool gray() { return (pc.flags & 8u) != 0u; }  // 4:0:0: chroma written as 128   // field macroblock of an MBAFF frame

// Where a macroblock's rows are in the current picture: first row and row
// step (in rows of the current picture). A field macroblock of an MBAFF pair
// takes every other row of the pair, starting at the pair's top row for the
// top macroblock and the row below it for the bottom one.
ivec2 mb_rows(int mby, bool fieldmb, int h) {
  if (fieldmb) return ivec2((mby & ~1) * h + (mby & 1), 2);
  return ivec2(mby * h, 1);
}

uint mb_word(uint mb, uint w) { return mbrec[mb * MB_WORDS + w]; }

int coef(uint off, uint i) {
  uint w = coefw[off + (i >> 1)];
  return (i & 1u) != 0u ? (int(w) >> 16) : ((int(w) << 16) >> 16);
}

int clip255(int v) { return clamp(v, 0, 255); }
int s16(int v) { return (v << 16) >> 16; }  // FFmpeg stores 8-bit coefficients as int16

uint get_px(uint base, uint stride, int x, int y) {
  uint w = pool[base + uint(y) * stride + uint(x >> 2)];
  return (w >> (uint(x & 3) * 8u)) & 0xFFu;
}

// Dequantisation as FFmpeg's parser would have done it: (level * dq + 32) >> 6,
// dq = dequant table entry for (list, qp, storage position), stored as int16.
uint dq4(uint set, uint list, uint qp, uint pos) { return dqw[set + (list * 52u + qp) * 16u + pos]; }
uint dq8(uint set, uint list, uint qp, uint pos) { return dqw[set + 6u * 52u * 16u + (list * 52u + qp) * 64u + pos]; }
int deq(int level, uint q) { return s16((level * int(q) + 32) >> 6); }

// One 4-point inverse transform column/row as in ff_h264_idct_add (pass 1
// and pass 2 have the same butterfly).
void idct4_1d(int a0, int a1, int a2, int a3, out int o0, out int o1, out int o2, out int o3) {
  int z0 = a0 + a2;
  int z1 = a0 - a2;
  int z2 = (a1 >> 1) - a3;
  int z3 = a1 + (a3 >> 1);
  o0 = z0 + z3;
  o1 = z1 + z2;
  o2 = z1 - z2;
  o3 = z0 - z3;
}

void idct8_1d(int c[8], out int o[8]) {
  int a0 = c[0] + c[4];
  int a2 = c[0] - c[4];
  int a4 = (c[2] >> 1) - c[6];
  int a6 = (c[6] >> 1) + c[2];
  int b0 = a0 + a6;
  int b2 = a2 + a4;
  int b4 = a2 - a4;
  int b6 = a0 - a6;
  int a1 = -c[3] + c[5] - c[7] - (c[7] >> 1);
  int a3 = c[1] + c[7] - c[3] - (c[3] >> 1);
  int a5 = -c[1] + c[7] + c[5] + (c[5] >> 1);
  int a7 = c[3] + c[5] + c[1] + (c[1] >> 1);
  int b1 = (a7 >> 2) + a1;
  int b3 = a3 + (a5 >> 2);
  int b5 = (a3 >> 2) - a5;
  int b7 = a7 - (a1 >> 2);
  o[0] = b0 + b7;
  o[7] = b0 - b7;
  o[1] = b2 + b5;
  o[6] = b2 - b5;
  o[2] = b4 + b3;
  o[5] = b4 - b3;
  o[3] = b6 + b1;
  o[4] = b6 - b1;
}

// Luma 4x4 block index (decode order) -> position in the macroblock.
ivec2 blk4_pos(uint i) {
  return ivec2(int((i & 1u) * 4u + ((i >> 2) & 1u) * 8u), int(((i >> 1) & 1u) * 4u + ((i >> 3) & 1u) * 8u));
}
// Raster 4x4 position -> decode-order block index.
uint blk4_index(uint bx, uint by) {
  return (bx & 1u) + ((by & 1u) << 1) + ((bx & 2u) << 1) + ((by & 2u) << 2);
}

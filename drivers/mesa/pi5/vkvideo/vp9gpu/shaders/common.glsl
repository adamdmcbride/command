// vp9gpu shared shader declarations: descriptor layout, frame parameters and
// pixel access. Every pipeline uses the same set layout (see vp9vk.cpp).
// Build with -DHBD for 16-bit samples (profiles 2/3), without for 8-bit.
// SPDX-License-Identifier: BSD-3-Clause
#extension GL_EXT_shader_8bit_storage : require
#extension GL_EXT_shader_16bit_storage : require

#ifdef HBD
#define PXT uint16_t
#define TOPX(v) uint16_t(v)
#else
#define PXT uint8_t
#define TOPX(v) uint8_t(v)
#endif

struct PlaneInfo {
  int off;     // first sample of the plane in the frame buffer
  int stride;  // samples per row
  int w;       // current frame: y_width/uv_width (8-aligned); refs: crop size
  int h;
};

layout(std430, set = 0, binding = 0) coherent buffer CurFrame { PXT cur[]; };
layout(std430, set = 0, binding = 1) readonly buffer Ref0 { PXT ref0[]; };
layout(std430, set = 0, binding = 2) readonly buffer Ref1 { PXT ref1[]; };
layout(std430, set = 0, binding = 3) readonly buffer Ref2 { PXT ref2[]; };

layout(std430, set = 0, binding = 4) readonly buffer Params {
  int bd;
  int pix_max;
  int ss_x;
  int ss_y;
  PlaneInfo pl[3];       // current frame
  PlaneInfo rpl[9];      // reference k plane p at [k * 3 + p]
  uint lf_thr[64];       // mblim | lim << 8 | hev_thr << 16 per filter level
  int kernels[4 * 16 * 8];  // vp9_filter_kernels[filter][phase][tap]
};

layout(std430, set = 0, binding = 5) readonly buffer InterRecs { uint inter_rec[]; };
layout(std430, set = 0, binding = 6) readonly buffer TxRecs { uvec4 tx_rec[]; };
layout(std430, set = 0, binding = 7) readonly buffer Coefs { ivec2 coef[]; };
layout(std430, set = 0, binding = 8) coherent buffer Resid { int resid[]; };
layout(std430, set = 0, binding = 9) readonly buffer IntraRecs { uvec4 intra_rec[]; };
layout(std430, set = 0, binding = 10) readonly buffer Chains { uvec4 chain[]; };
layout(std430, set = 0, binding = 11) readonly buffer LfCells { uint lf_cell[]; };
layout(std430, set = 0, binding = 12) readonly buffer StepList { uint step_list[]; };

layout(push_constant) uniform Push {
  uint base;   // first record / list entry of this dispatch
  uint count;  // records in this dispatch
  uint arg0;
  uint arg1;
} pc;

int cur_get(int plane, int x, int y) {
  return int(cur[pl[plane].off + y * pl[plane].stride + x]);
}
void cur_set(int plane, int x, int y, int v) {
  cur[pl[plane].off + y * pl[plane].stride + x] = TOPX(v);
}
int clip_px(int v) { return clamp(v, 0, pix_max); }

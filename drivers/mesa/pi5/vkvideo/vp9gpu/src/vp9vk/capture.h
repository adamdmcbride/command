// vp9gpu capture: libvpx parses each frame on the CPU (headers, probabilities,
// modes, motion vectors, coefficients); the hooks in
// patches/0001-gpu-reconstruction-hooks.patch hand every block to this code,
// which turns it into GPU work records instead of reconstructing it.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cstdint>
#include <vector>

namespace vp9gpu {

// Per-plane geometry of one frame slot as the shaders see it.
struct PlaneGeom {
  int32_t off, stride, w, h;
};

// Everything the GPU needs to reconstruct one coded frame.
struct FrameWork {
  bool decoded = false;   // false for show_existing_frame
  bool show = false;
  int show_slot = -1;     // libvpx frame buffer index to output
  int slot = -1;          // libvpx frame buffer index being decoded
  int ref_slot[3] = {-1, -1, -1};
  int width = 0, height = 0;       // crop size
  int aligned_w = 0, aligned_h = 0;  // y_width / y_height (8-aligned)
  int ss_x = 1, ss_y = 1, bd = 8;
  int sb_cols = 0, sb_rows = 0;
  bool intra_only = true;

  std::vector<uint32_t> inter;             // 8 words per prediction block
  std::vector<uint32_t> tx[4];             // 4 words per transform block
  std::vector<int32_t> coef;               // (raster position, value) pairs
  uint32_t resid_words = 0;
  std::vector<std::vector<uint32_t>> sb_intra;  // per (sb, plane), 4 words per record
  std::vector<uint32_t> intra;             // concatenated chains, 4 words per record
  std::vector<uint32_t> chains;            // (first record, count, 0, 0), sorted by step
  std::vector<uint32_t> chain_steps;       // first chain of each step, plus end
  bool lf = false;
  std::vector<uint32_t> lf_cells;          // 192 per superblock
  std::vector<uint32_t> lf_list;           // superblocks sorted by step
  std::vector<uint32_t> lf_steps;          // first list entry of each step, plus end
  uint32_t lf_thr[64] = {};

  void Reset(int sb_cols_, int sb_rows_);
};

}  // namespace vp9gpu

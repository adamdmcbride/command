// The GPU shaders read MB_MODE_INFO straight from host memory with fixed byte
// offsets (libav1/dx/shaders/mode_info.h, written for MSVC x64). This checks at
// compile time that GCC/aarch64 lays the struct out the same way.
// SPDX-License-Identifier: BSD-2-Clause
#include <cstddef>
#include <cstdio>

extern "C" {
#include "av1/common/blockd.h"
}

static_assert(sizeof(void *) == 8, "mode_info_grid holds 64-bit pointers");
static_assert(sizeof(MB_MODE_INFO) == 224, "ModeInfoSize in mode_info.h");
static_assert(offsetof(MB_MODE_INFO, palette_mode_info) == 0, "palette");
static_assert(offsetof(MB_MODE_INFO, wm_params) == 52, "wm_params");
static_assert(offsetof(MB_MODE_INFO, interinter_comp) == 96, "interinter_comp");
static_assert(offsetof(MB_MODE_INFO, filter_intra_mode_info) == 112, "filter_intra_mode_info");
static_assert(offsetof(MB_MODE_INFO, mv) == 116, "mv");
static_assert(offsetof(MB_MODE_INFO, interp_filters) == 124, "interp_filters");
static_assert(offsetof(MB_MODE_INFO, delta_lf) == 144, "delta_lf");
static_assert(offsetof(MB_MODE_INFO, mi_row) == 160, "mi_row");
static_assert(offsetof(MB_MODE_INFO, cfl_alpha_signs) == 180, "cfl_alpha_signs");
static_assert(offsetof(MB_MODE_INFO, comp_group_idx) == 184, "comp_idx");
static_assert(offsetof(MB_MODE_INFO, sb_type) == 188, "block_type");
static_assert(offsetof(MB_MODE_INFO, mode) == 192, "modes");
static_assert(offsetof(MB_MODE_INFO, use_wedge_interintra) == 196, "intra_mode_flags");
static_assert(offsetof(MB_MODE_INFO, tx_size) == 200, "tx_info");
static_assert(offsetof(MB_MODE_INFO, inter_tx_size) == 204, "inter_tx_size");
static_assert(offsetof(MB_MODE_INFO, seg_id_predicted) == 220, "seg_cdef_flags");

int main() {
  printf("MB_MODE_INFO layout matches mode_info.h (%zu bytes)\n", sizeof(MB_MODE_INFO));
  return 0;
}

// Per-run statistics the Vulkan port of the av1-xbox-one decoder fills in when
// the caller passes a pointer in aom_codec_dec_cfg_t::gpu_stats.
// SPDX-License-Identifier: BSD-2-Clause
#pragma once

#include <cstdint>

// Stage ids are the upstream perf-marker indexes (dx/*.cpp PutPerfMarker);
// the Vulkan port adds 2, 8, 9, 10, 11 and 12. A timestamp interval is
// charged to the marker that ends it.
enum {
  AV1GPU_STAGE_START = 0,
  AV1GPU_STAGE_PRED_BLOCKS = 1,  // gen_pred_blocks: block lists for prediction
  AV1GPU_STAGE_IDCT = 2,         // fill + sort + inverse transforms
  AV1GPU_STAGE_INTRA = 3,        // reconstruct (palette/residual add) + intra iterations
  AV1GPU_STAGE_CDEF = 4,
  AV1GPU_STAGE_LR = 5,           // loop restoration
  AV1GPU_STAGE_COPY_PLANE = 6,   // copy into the output layout
  AV1GPU_STAGE_FILMGRAIN = 7,    // film grain (or copy when no grain)
  AV1GPU_STAGE_INTER = 8,        // all inter prediction passes
  AV1GPU_STAGE_LOOPFILTER = 9,   // deblocking (block-list generation + filters)
  AV1GPU_STAGE_SUPERRES = 10,
  AV1GPU_STAGE_EXT_BORDERS = 11, // reference border extension
  AV1GPU_STAGE_COPY_OUT = 12,    // buffer copy to the host-visible output
  AV1GPU_STAGE_END = 15,
  AV1GPU_STAGES = 16,
};

struct av1gpu_stats {
  double stage_ms[AV1GPU_STAGES];
  double record_ms;      // CPU: recording + submitting GPU work
  uint64_t gpu_frames;   // frames with timestamp results
  uint64_t submits;
  uint64_t dispatches;
  uint64_t barriers;
  uint64_t gpu_errors;
};

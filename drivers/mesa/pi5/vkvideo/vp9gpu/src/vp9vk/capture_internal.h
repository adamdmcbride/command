// libvpx internals used by the capture code (compiled as C++).
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <string>

#include "./vpx_config.h"
#include "vp9/common/vp9_blockd.h"
#include "vp9/common/vp9_filter.h"
#include "vp9/common/vp9_loopfilter.h"
#include "vp9/common/vp9_onyxc_int.h"
#include "vp9/common/vp9_reconinter.h"
#include "vp9/common/vp9_scan.h"
#include "vp9/decoder/vp9_decoder.h"
#include "vp9/decoder/vp9_detokenize.h"
#include "vp9vk/capture.h"

namespace vp9gpu {
void CaptureBlock(FrameWork &fw, VP9Decoder *pbi, TileWorkerData *twd, int mi_row, int mi_col,
                  BLOCK_SIZE bsize, int bwl, int bhl);
bool CaptureFinish(FrameWork &fw, VP9Decoder *pbi, std::string &error);
}  // namespace vp9gpu

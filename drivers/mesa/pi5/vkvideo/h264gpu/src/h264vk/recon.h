// h264gpu reconstruction front end: receives FFmpeg's parsed macroblocks,
// slices and loop-filter edges through the h264gpu hook interface
// (libavcodec/h264gpu_hook.h), lays them out for the shaders and submits one
// command buffer per picture to h264vk::Backend.
// SPDX-License-Identifier: BSD-2-Clause
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "h264vk.h"

extern "C" {
#include "libavcodec/avcodec.h"
#include "libavcodec/h264gpu_hook.h"
}

namespace h264vk {

class Recon {
 public:
  explicit Recon(Backend &b, bool merge = true) : be_(b), merge_(merge) {}
  ~Recon();
  const H264GpuHooks *hooks();
  // AVCodecContext.get_buffer2 (set avctx->opaque to this).
  static int GetBuffer(AVCodecContext *avctx, AVFrame *frame, int flags);

  // Picture-pool slot and crop of an output frame. Waits for the GPU.
  struct View {
    const uint8_t *plane[3];
    uint32_t stride[3];
    int width, height;
  };
  bool Map(const AVFrame *frame, View &v);

  const std::string &error() const { return error_; }
  bool failed() const { return !error_.empty(); }
  double record_ms() const { return record_ms_; }
  uint64_t unsupported() const { return unsupported_; }

 private:
  struct Slot {
    bool used = false;
    uint64_t seq = 0;   // last submission that wrote it
    uint8_t *cpu = nullptr;
    size_t cpu_size = 0;
    int ls[3] = {0, 0, 0};
    size_t off[3] = {0, 0, 0};
  };
  struct SlotRef {
    Recon *self;
    uint32_t slot;
  };
  static void FreeBuffer(void *opaque, uint8_t *data);
  static void HookSlice(void *o, const H264GpuSlice *s);
  static void HookMb(void *o, const H264GpuMb *m);
  static void HookLfMb(void *o, int x, int y);
  static void HookEdge(void *o, int kind, uint8_t *pix, ptrdiff_t stride, int alpha, int beta, const int8_t *tc0);
  static void HookPicEnd(void *o, AVFrame *cur, int structure);

  int SlotOf(const AVFrame *f) const;
  void Fail(const std::string &e) {
    if (error_.empty()) error_ = e;
  }
  void BeginPicture(const H264GpuSlice *s);
  void EndPicture();
  void FlushLfMb();

  Backend &be_;
  bool merge_;   // issue deblock wave t with intra wave t+lag (one barrier)
  H264GpuHooks hooks_{};
  std::vector<Slot> slots_;
  uint32_t mbw_ = 0, mbh_ = 0;   // frame size in macroblocks (pool layout)
  std::string error_;
  uint64_t unsupported_ = 0;
  double record_ms_ = 0;

  // current picture
  bool active_ = false;
  Frame *fr_ = nullptr;
  int cur_slot_ = -1;
  int structure_ = 3;
  bool mbaff_ = false;
  bool gray_ = false;   // 4:0:0: chroma planes stay at 128 (as FFmpeg's yuv420p output)
  uint32_t pmbw_ = 0, pmbh_ = 0;   // picture size in macroblocks
  uint32_t coef_words_ = 0, slice_words_ = 0, edge_count_ = 0, dq_sets_ = 0;
  uint32_t cur_slice_ = 0;
  const void *dq_keys_[4] = {};
  uint32_t dq_offs_[4] = {};
  std::vector<uint32_t> inter_;
  std::vector<uint32_t> intra_;    // mb index
  std::vector<uint32_t> edge_off_, edge_cnt_;
  int lf_mb_ = -1;
  std::vector<uint32_t> lf_order_;
  std::vector<uint32_t> edge_tmp_;
};

}  // namespace h264vk

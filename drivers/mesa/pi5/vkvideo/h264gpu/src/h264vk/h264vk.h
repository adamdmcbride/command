// h264vk: the Vulkan compute backend of h264gpu (H.264 reconstruction on the
// GPU, entropy decoding on the CPU). Written for Command OS (Pi 5, V3DV).
//
// Design rules (shared with av1gpu, so the code can later run inside a
// Vulkan driver):
//  - no window system, no global state: everything hangs off a Backend built
//    from handles the caller passes in (DeviceCreateInfo);
//  - SPIR-V comes from a caller-supplied loader;
//  - one command buffer per picture; several pictures can be in flight
//    (a ring of Frame upload contexts).
//
// SPDX-License-Identifier: BSD-2-Clause
#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace h264vk {

struct DeviceCreateInfo {
  PFN_vkGetInstanceProcAddr gipa = nullptr;
  VkInstance instance = VK_NULL_HANDLE;
  VkPhysicalDevice phys = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  VkQueue queue = VK_NULL_HANDLE;
  uint32_t family = 0;
  // Returns the SPIR-V words of a shader ("inter", "intra", "deblock").
  std::function<bool(const std::string &name, std::vector<uint32_t> &words)> load_spirv;
  bool timing = false;
  int frames_in_flight = 3;
};

struct DeviceFns {
#define H264VK_FN(name) PFN_##name name = nullptr;
#include "h264vk_fns.inc"
#undef H264VK_FN
};

// Must match the push-constant block in shaders/common.glsl.
struct Push {
  uint32_t list_off;
  uint32_t cur_y, cur_cb, cur_cr;
  uint32_t ystride, cstride;
  uint32_t mbw, mbh;
  uint32_t slot_words;
  uint32_t frame_ystride, frame_cstride;
  uint32_t cb_off, cr_off;
  uint32_t ref_w, ref_h;
  uint32_t flags;
};

struct Buffer {
  VkBuffer buffer = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  size_t size = 0;
  void *host = nullptr;
};

enum Pipe { kInter = 0, kIntra = 1, kDeblock = 2, kPipeCount };
enum Stage { kStageInter = 0, kStageIntra, kStageDeblock, kStageCount };

struct Dispatch {
  Pipe pipe;
  uint32_t list_off;
  uint32_t groups;
  bool barrier = true;   // compute barrier after this dispatch
};

// Upload context for one picture in flight.
struct Frame {
  Buffer mb, coef, slices, lists, edges, dq;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  VkDescriptorSet set = VK_NULL_HANDLE;
  uint64_t seq = 0;       // submission number, 0 = never submitted
  bool pending = false;
  int index = 0;
};

struct Stats {
  uint64_t pictures = 0, dispatches = 0, barriers = 0;
  double stage_ms[kStageCount] = {0, 0, 0};
  double gpu_wait_ms = 0;
};

class Backend {
 public:
  bool Init(const DeviceCreateInfo &ci, std::string &error);
  void Destroy();

  // Pool of decoded pictures: `slots` frames of mbw x mbh macroblocks
  // (8-bit 4:2:0). Grows keep the contents (waits for the GPU).
  bool EnsurePool(uint32_t mbw, uint32_t mbh, uint32_t slots, std::string &error);
  uint32_t slot_words() const { return slot_words_; }
  uint32_t slots() const { return slots_; }
  const uint8_t *slot_bytes(uint32_t slot) const {
    return static_cast<const uint8_t *>(pool_.host) + size_t(slot) * slot_words_ * 4;
  }
  uint32_t pool_mbw() const { return mbw_; }
  uint32_t pool_mbh() const { return mbh_; }

  // Upload buffers sized for pictures of up to mbs macroblocks.
  bool EnsureFrames(uint32_t mbs, std::string &error);
  // Waits until the ring entry is free and returns it.
  Frame &Acquire();
  // Grows one of a frame's upload buffers (only between Acquire and Submit;
  // contents are kept).
  bool GrowFrameBuffer(Frame &f, Buffer Frame::*which, size_t bytes, std::string &error);
  // Records the dispatches (a barrier after each that asks for one) and submits. Stage marks
  // give the dispatch index where each stage starts.
  bool Submit(Frame &f, const Push &push, const std::vector<Dispatch> &d, const int stage_start[kStageCount],
              std::string &error);
  // Waits for submission `seq` to complete (0 returns at once).
  void Wait(uint64_t seq);
  void WaitIdle();

  const Stats &stats() const { return stats_; }
  const std::string &device_name() const { return device_name_; }
  VkDeviceSize max_storage_range() const { return max_storage_; }

 private:
  bool CreateBuffer(size_t bytes, bool device_pref, Buffer &b, std::string &error);
  void DestroyBuffer(Buffer &b);
  void UpdateSet(Frame &f);
  void Collect(Frame &f);

  DeviceCreateInfo ci_;
  DeviceFns fn_;
  VkPhysicalDeviceMemoryProperties memprops_{};
  VkDeviceSize max_storage_ = 0;
  float ts_period_ns_ = 0;
  bool timestamps_ = false;
  std::string device_name_;
  VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout layout_ = VK_NULL_HANDLE;
  VkPipeline pipes_[kPipeCount] = {};
  VkDescriptorPool dpool_ = VK_NULL_HANDLE;
  VkCommandPool cpool_ = VK_NULL_HANDLE;
  VkQueryPool queries_ = VK_NULL_HANDLE;
  Buffer pool_;
  uint32_t mbw_ = 0, mbh_ = 0, slots_ = 0, slot_words_ = 0;
  uint32_t frame_mbs_ = 0;
  std::vector<Frame> frames_;
  int next_frame_ = 0;
  uint64_t seq_ = 0;
  Stats stats_;
};

}  // namespace h264vk

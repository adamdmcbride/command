// av1vk: the Vulkan compute backend that replaces the D3D12 host layer of
// AOMedia av1-xbox-one (libav1/dx). Written for Command OS (Pi 5, V3DV).
//
// Design rules (so the code can later run inside a Vulkan driver):
//  - no window system, no global state: every object hangs off a Device that is
//    built from handles the caller passes in (instance, physical device,
//    device, queue, vkGetInstanceProcAddr);
//  - the D3D12 root-signature model is kept: a RootSignature has S read-only
//    storage buffers (t0..), U read/write storage buffers (u0..), C constant
//    buffers (b0..) and optionally one block of inline 32-bit constants
//    (b[C]). Binding n of descriptor set 0 is root slot n. Constant buffers and
//    inline constants are dynamic uniform buffers, so one cached descriptor set
//    per (signature, buffers) serves every dispatch;
//  - "GPU virtual addresses" are (buffer id << 40 | offset), resolved at
//    dispatch time, so the upstream dispatch code keeps its shape.
//
// SPDX-License-Identifier: BSD-2-Clause
#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace av1vk {

using GpuVa = uint64_t;

struct DeviceFns {
#define AV1VK_FN(name) PFN_##name name = nullptr;
#include "av1vk_fns.inc"
#undef AV1VK_FN
};

enum class MemType : int {
  DeviceOnly = 0,
  DeviceUpload = 1,
  HostRW = 2,
  ReadBack = 3,
  DeviceOnlyConst = 4,
  UploadUAV = 5,
};

class Device;

class Buffer {
 public:
  GpuVa GetGPUVirtualAddress() const { return (static_cast<GpuVa>(id_) << 40); }
  VkBuffer handle() const { return buffer_; }
  size_t size() const { return size_; }
  void *host_ptr() const { return host_; }
  uint32_t id() const { return id_; }
  bool coherent() const { return coherent_; }

 private:
  friend class Device;
  VkBuffer buffer_ = VK_NULL_HANDLE;
  VkDeviceMemory memory_ = VK_NULL_HANDLE;
  size_t size_ = 0;
  void *host_ = nullptr;
  uint32_t id_ = 0;
  bool coherent_ = true;
  MemType type_ = MemType::DeviceOnly;
};

struct RootSignature {
  int srv = 0, uav = 0, cbv = 0, inline_count = 0;  // inline_count in 32-bit values
  int slots = 0;                                    // srv + uav + cbv + (inline ? 1 : 0)
  VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
  VkPipelineLayout layout = VK_NULL_HANDLE;
};

struct Pipeline {
  std::string name;
  RootSignature *sig = nullptr;
  VkPipeline pipeline = VK_NULL_HANDLE;
};

// Loads SPIR-V by shader name ("idct4x4", "inter_main_hbd", ...).
using SpirvLoader = std::function<bool(const std::string &name, std::vector<uint32_t> &code)>;

struct DeviceCreateInfo {
  VkInstance instance = VK_NULL_HANDLE;
  VkPhysicalDevice physical_device = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  VkQueue queue = VK_NULL_HANDLE;
  uint32_t queue_family_index = 0;
  PFN_vkGetInstanceProcAddr get_instance_proc_addr = nullptr;
  std::mutex *queue_mutex = nullptr;  // optional: shared lock for vkQueueSubmit
  SpirvLoader spirv_loader;
  bool timestamps = false;      // write per-stage GPU timestamps
  bool barrier_all = false;     // debug: memory barrier after every dispatch
  bool sync_each = false;       // debug: submit and wait after every dispatch, log its name
  int max_markers = 32;
};

class Device {
 public:
  ~Device();
  bool Init(const DeviceCreateInfo &ci);
  void Release();

  Buffer *CreateBuffer(size_t size, MemType type, const char *name);
  void DestroyBuffer(Buffer *b);
  // Copies host data into a buffer (map + memcpy; falls back to a staging copy
  // when the memory is not host visible).
  bool Upload(Buffer *dst, const void *data, size_t size, size_t dst_offset = 0);
  void FlushHost(Buffer *b, size_t offset, size_t size);
  void InvalidateHost(Buffer *b, size_t offset, size_t size);

  RootSignature *CreateRootSignature(int srv, int uav, int cbv, int inline_count);
  Pipeline *CreatePipeline(const std::string &name, RootSignature *sig);

  // Resolves a GpuVa from Buffer::GetGPUVirtualAddress() (+ offset).
  Buffer *Resolve(GpuVa va, uint64_t *offset) const;
  VkDescriptorSet GetSet(RootSignature *sig, const uint32_t *buffer_ids, int count);

  VkResult Submit(VkCommandBuffer cb, VkFence fence);
  bool RunOnce(const std::function<void(VkCommandBuffer)> &record);

  const DeviceFns &fn() const { return fn_; }
  VkDevice vk() const { return device_; }
  const VkPhysicalDeviceLimits &limits() const { return limits_; }
  float timestamp_period() const { return limits_.timestampPeriod; }
  bool timestamps() const { return ci_.timestamps; }
  bool barrier_all() const { return ci_.barrier_all; }
  bool sync_each() const { return ci_.sync_each; }
  int max_markers() const { return ci_.max_markers; }
  uint32_t queue_family() const { return ci_.queue_family_index; }
  Buffer *dummy() const { return dummy_; }
  size_t cbv_range() const { return cbv_range_; }
  Buffer *buffer(uint32_t id) { return id && id <= buffers_.size() ? buffers_[id - 1] : nullptr; }
  std::string error;

 private:
  int FindMemoryType(MemType type, bool *coherent) const;
  DeviceCreateInfo ci_;
  VkDevice device_ = VK_NULL_HANDLE;
  DeviceFns fn_;
  VkPhysicalDeviceLimits limits_{};
  VkPhysicalDeviceMemoryProperties memprops_{};
  VkPipelineCache cache_ = VK_NULL_HANDLE;
  std::vector<Buffer *> buffers_;  // id - 1 -> buffer
  std::vector<RootSignature *> sigs_;
  std::vector<Pipeline *> pipelines_;
  mutable std::mutex mutex_;  // buffers_, descriptor cache, pools
  std::vector<VkDescriptorPool> pools_;
  std::unordered_map<std::string, VkDescriptorSet> sets_;
  std::mutex local_queue_mutex_;
  Buffer *dummy_ = nullptr;
  size_t cbv_range_ = 65536;
};

// One recorded+submitted unit of GPU work (one per in-flight frame).
class CommandList {
 public:
  ~CommandList();
  bool Init(Device *dev, size_t inline_ring_bytes);
  void Release();

  void Begin();
  void End();
  VkResult Submit();
  bool Wait();  // waits for the last Submit()

  void SetComputeRootSignature(RootSignature *sig);
  void SetPipelineState(Pipeline *p);
  void SetComputeRootShaderResourceView(uint32_t slot, GpuVa va) { SetView(slot, va); }
  void SetComputeRootUnorderedAccessView(uint32_t slot, GpuVa va) { SetView(slot, va); }
  void SetComputeRootConstantBufferView(uint32_t slot, GpuVa va) { SetView(slot, va); }
  void SetComputeRoot32BitConstants(uint32_t slot, uint32_t count, const void *data, uint32_t first);
  void Dispatch(uint32_t x, uint32_t y, uint32_t z);
  void UavBarrier();
  // Compute writes -> transfer -> host read (and back to compute).
  void CopyBufferRegion(Buffer *dst, uint64_t dst_offset, Buffer *src, uint64_t src_offset, uint64_t size);

  // GPU timestamps: Marker(stage) ends 'stage'. Results after Wait().
  void Marker(int stage);
  int ReadMarkers(int *stages, double *ms, int max);  // returns count of intervals

  uint32_t dispatch_count() const { return dispatches_; }
  uint32_t barrier_count() const { return barriers_; }

 private:
  void SetView(uint32_t slot, GpuVa va);
  Device *dev_ = nullptr;
  VkCommandPool pool_ = VK_NULL_HANDLE;
  VkCommandBuffer cb_ = VK_NULL_HANDLE;
  VkFence fence_ = VK_NULL_HANDLE;
  VkQueryPool queries_ = VK_NULL_HANDLE;
  Buffer *ring_ = nullptr;
  size_t ring_ptr_ = 0;
  RootSignature *sig_ = nullptr;
  Pipeline *pipe_ = nullptr;
  Pipeline *bound_pipe_ = nullptr;
  struct Slot {
    uint32_t buffer = 0;  // buffer id (0 = unset)
    uint64_t offset = 0;
  } slots_[16];
  uint32_t inline_[16] = {};
  bool submitted_ = false;
  bool transfer_dirty_ = false;
  std::vector<int> marker_stages_;
  uint32_t dispatches_ = 0;
  uint32_t barriers_ = 0;
};

}  // namespace av1vk

// av1vk: Vulkan compute backend for the av1-xbox-one GPU AV1 decoder.
// SPDX-License-Identifier: BSD-2-Clause
#include "av1vk.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace av1vk {

namespace {
constexpr int kMaxSlots = 16;
constexpr uint32_t kSetsPerPool = 256;

size_t AlignUp(size_t v, size_t a) { return (v + a - 1) / a * a; }
}  // namespace

Device::~Device() { Release(); }

bool Device::Init(const DeviceCreateInfo &ci) {
  ci_ = ci;
  device_ = ci.device;
  if (!ci.get_instance_proc_addr || !device_ || !ci.queue) {
    error = "missing handles";
    return false;
  }
#define AV1VK_INSTANCE_FN(name) \
  fn_.name = reinterpret_cast<PFN_##name>(ci.get_instance_proc_addr(ci.instance, #name));
#define AV1VK_FN(name)
#include "av1vk_fns.inc"
#undef AV1VK_FN
#define AV1VK_INSTANCE_FN(name)
#define AV1VK_FN(name) fn_.name = reinterpret_cast<PFN_##name>(fn_.vkGetDeviceProcAddr(device_, #name));
#include "av1vk_fns.inc"
#undef AV1VK_FN
#define AV1VK_FN(name)                     \
  if (!fn_.name) {                         \
    error = std::string("no entry ") + #name; \
    return false;                          \
  }
#include "av1vk_fns.inc"
#undef AV1VK_FN

  VkPhysicalDeviceProperties props;
  fn_.vkGetPhysicalDeviceProperties(ci.physical_device, &props);
  limits_ = props.limits;
  fn_.vkGetPhysicalDeviceMemoryProperties(ci.physical_device, &memprops_);

  VkPipelineCacheCreateInfo pc{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
  if (fn_.vkCreatePipelineCache(device_, &pc, nullptr, &cache_) != VK_SUCCESS) cache_ = VK_NULL_HANDLE;
  cbv_range_ = 65536;  // idct scan tables are 48 KB cbuffers
  if (cbv_range_ > limits_.maxUniformBufferRange) cbv_range_ = limits_.maxUniformBufferRange;
  dummy_ = CreateBuffer(cbv_range_, MemType::DeviceUpload, "dummy");
  if (!dummy_) return false;
  memset(dummy_->host_ptr(), 0, dummy_->size());
  return true;
}

void Device::Release() {
  if (!device_) return;
  for (Pipeline *p : pipelines_) {
    if (p->pipeline) fn_.vkDestroyPipeline(device_, p->pipeline, nullptr);
    delete p;
  }
  pipelines_.clear();
  for (RootSignature *s : sigs_) {
    fn_.vkDestroyPipelineLayout(device_, s->layout, nullptr);
    fn_.vkDestroyDescriptorSetLayout(device_, s->set_layout, nullptr);
    delete s;
  }
  sigs_.clear();
  for (VkDescriptorPool p : pools_) fn_.vkDestroyDescriptorPool(device_, p, nullptr);
  pools_.clear();
  sets_.clear();
  for (Buffer *b : buffers_)
    if (b) DestroyBuffer(b);
  buffers_.clear();
  if (cache_) fn_.vkDestroyPipelineCache(device_, cache_, nullptr);
  cache_ = VK_NULL_HANDLE;
  device_ = VK_NULL_HANDLE;
}

int Device::FindMemoryType(MemType type, bool *coherent) const {
  const VkMemoryPropertyFlags kHV = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
  const VkMemoryPropertyFlags kHC = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  const VkMemoryPropertyFlags kCached = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
  const VkMemoryPropertyFlags kDL = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  std::vector<VkMemoryPropertyFlags> prefs;
  switch (type) {
    case MemType::DeviceOnly:
    case MemType::DeviceOnlyConst:
      prefs = {kDL, kHV, 0};
      break;
    case MemType::DeviceUpload:
    case MemType::UploadUAV:
      prefs = {kHV | kHC | kDL, kHV | kHC};
      break;
    case MemType::HostRW:  // the CPU parser reads this memory: cached first
    case MemType::ReadBack:
      prefs = {kHV | kHC | kCached, kHV | kCached, kHV | kHC};
      break;
  }
  for (VkMemoryPropertyFlags want : prefs) {
    for (uint32_t i = 0; i < memprops_.memoryTypeCount; ++i) {
      if ((memprops_.memoryTypes[i].propertyFlags & want) == want) {
        *coherent = (memprops_.memoryTypes[i].propertyFlags & kHC) != 0;
        return static_cast<int>(i);
      }
    }
  }
  return -1;
}

Buffer *Device::CreateBuffer(size_t size, MemType type, const char *name) {
  size = AlignUp(size ? size : 256, 256);
  // Every buffer may be bound whole as a storage buffer (descriptors always
  // start at offset 0), so it must fit the device's storage range; a clamped
  // descriptor would silently drop accesses past the limit.
  // AV1VK_IGNORE_STORAGE_LIMIT=1: test-only escape for lavapipe, whose
  // reported 128 MiB limit is below the 4K frame pool (outside the spec; never
  // for real drivers).
  static const bool ignore_limit = getenv("AV1VK_IGNORE_STORAGE_LIMIT") != nullptr;
  if (size > limits_.maxStorageBufferRange && !ignore_limit) {
    error = std::string("buffer ") + name + " needs " + std::to_string(size) +
            " bytes, above maxStorageBufferRange " + std::to_string(limits_.maxStorageBufferRange);
    return nullptr;
  }
  Buffer *b = new Buffer();
  b->size_ = size;
  b->type_ = type;
  VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bi.size = size;
  bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
             VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  if (fn_.vkCreateBuffer(device_, &bi, nullptr, &b->buffer_) != VK_SUCCESS) {
    error = std::string("vkCreateBuffer failed: ") + name;
    delete b;
    return nullptr;
  }
  VkMemoryRequirements req;
  fn_.vkGetBufferMemoryRequirements(device_, b->buffer_, &req);
  bool coherent = true;
  int mt = FindMemoryType(type, &coherent);
  // restrict to the types the buffer accepts
  if (mt < 0 || !(req.memoryTypeBits & (1u << mt))) {
    mt = -1;
    for (uint32_t i = 0; i < memprops_.memoryTypeCount; ++i)
      if (req.memoryTypeBits & (1u << i)) {
        mt = static_cast<int>(i);
        coherent = (memprops_.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
        break;
      }
  }
  VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ai.allocationSize = req.size;
  ai.memoryTypeIndex = static_cast<uint32_t>(mt);
  if (mt < 0 || fn_.vkAllocateMemory(device_, &ai, nullptr, &b->memory_) != VK_SUCCESS) {
    error = std::string("vkAllocateMemory failed: ") + name + " size " + std::to_string(size);
    fn_.vkDestroyBuffer(device_, b->buffer_, nullptr);
    delete b;
    return nullptr;
  }
  fn_.vkBindBufferMemory(device_, b->buffer_, b->memory_, 0);
  b->coherent_ = coherent;
  const bool hv = (memprops_.memoryTypes[mt].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
  if (hv) fn_.vkMapMemory(device_, b->memory_, 0, VK_WHOLE_SIZE, 0, &b->host_);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    buffers_.push_back(b);
    b->id_ = static_cast<uint32_t>(buffers_.size());
  }
  // D3D12 committed resources start zeroed; upstream relies on that.
  if (b->host_) {
    memset(b->host_, 0, size);
    FlushHost(b, 0, size);
  } else {
    RunOnce([&](VkCommandBuffer cb) {
      fn_.vkCmdFillBuffer(cb, b->buffer_, 0, VK_WHOLE_SIZE, 0);
      VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
      mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
      fn_.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb,
                               0, nullptr, 0, nullptr);
    });
  }
  return b;
}

void Device::DestroyBuffer(Buffer *b) {
  if (!b) return;
  if (b->host_) fn_.vkUnmapMemory(device_, b->memory_);
  fn_.vkDestroyBuffer(device_, b->buffer_, nullptr);
  fn_.vkFreeMemory(device_, b->memory_, nullptr);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (b->id_ && b->id_ <= buffers_.size()) buffers_[b->id_ - 1] = nullptr;
  }
  delete b;
}

void Device::FlushHost(Buffer *b, size_t offset, size_t size) {
  if (!b || b->coherent_ || !b->host_) return;
  VkMappedMemoryRange r{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
  r.memory = b->memory_;
  r.offset = offset / limits_.nonCoherentAtomSize * limits_.nonCoherentAtomSize;
  r.size = VK_WHOLE_SIZE;
  (void)size;
  fn_.vkFlushMappedMemoryRanges(device_, 1, &r);
}

void Device::InvalidateHost(Buffer *b, size_t offset, size_t size) {
  if (!b || b->coherent_ || !b->host_) return;
  VkMappedMemoryRange r{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
  r.memory = b->memory_;
  r.offset = offset / limits_.nonCoherentAtomSize * limits_.nonCoherentAtomSize;
  r.size = VK_WHOLE_SIZE;
  (void)size;
  fn_.vkInvalidateMappedMemoryRanges(device_, 1, &r);
}

bool Device::Upload(Buffer *dst, const void *data, size_t size, size_t dst_offset) {
  if (dst->host_) {
    memcpy(static_cast<uint8_t *>(dst->host_) + dst_offset, data, size);
    FlushHost(dst, dst_offset, size);
    return true;
  }
  Buffer *staging = CreateBuffer(size, MemType::DeviceUpload, "staging");
  if (!staging || !staging->host_) return false;
  memcpy(staging->host_, data, size);
  FlushHost(staging, 0, size);
  bool ok = RunOnce([&](VkCommandBuffer cb) {
    VkBufferCopy c{0, dst_offset, size};
    fn_.vkCmdCopyBuffer(cb, staging->buffer_, dst->buffer_, 1, &c);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    fn_.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0,
                             nullptr, 0, nullptr);
  });
  DestroyBuffer(staging);
  return ok;
}

RootSignature *Device::CreateRootSignature(int srv, int uav, int cbv, int inline_count) {
  RootSignature *s = new RootSignature();
  s->srv = srv;
  s->uav = uav;
  s->cbv = cbv;
  s->inline_count = inline_count;
  s->slots = srv + uav + cbv + (inline_count ? 1 : 0);
  std::vector<VkDescriptorSetLayoutBinding> b(s->slots);
  for (int i = 0; i < s->slots; ++i) {
    b[i].binding = static_cast<uint32_t>(i);
    b[i].descriptorType =
        i < srv + uav ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    b[i].descriptorCount = 1;
    b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
  }
  VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  li.bindingCount = static_cast<uint32_t>(b.size());
  li.pBindings = b.data();
  if (fn_.vkCreateDescriptorSetLayout(device_, &li, nullptr, &s->set_layout) != VK_SUCCESS) {
    delete s;
    return nullptr;
  }
  VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pi.setLayoutCount = 1;
  pi.pSetLayouts = &s->set_layout;
  if (fn_.vkCreatePipelineLayout(device_, &pi, nullptr, &s->layout) != VK_SUCCESS) {
    fn_.vkDestroyDescriptorSetLayout(device_, s->set_layout, nullptr);
    delete s;
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  sigs_.push_back(s);
  return s;
}

Pipeline *Device::CreatePipeline(const std::string &name, RootSignature *sig) {
  std::vector<uint32_t> code;
  if (!ci_.spirv_loader || !ci_.spirv_loader(name, code) || code.empty()) {
    error = "no SPIR-V for " + name;
    fprintf(stderr, "av1vk: %s\n", error.c_str());
    return nullptr;
  }
  VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  mi.codeSize = code.size() * 4;
  mi.pCode = code.data();
  VkShaderModule mod;
  if (fn_.vkCreateShaderModule(device_, &mi, nullptr, &mod) != VK_SUCCESS) return nullptr;
  VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
  ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
  ci.stage.module = mod;
  ci.stage.pName = "main";
  ci.layout = sig->layout;
  Pipeline *p = new Pipeline();
  p->name = name;
  p->sig = sig;
  VkResult r = fn_.vkCreateComputePipelines(device_, cache_, 1, &ci, nullptr, &p->pipeline);
  fn_.vkDestroyShaderModule(device_, mod, nullptr);
  if (r != VK_SUCCESS) {
    fprintf(stderr, "av1vk: pipeline %s failed (%d)\n", name.c_str(), r);
    delete p;
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  pipelines_.push_back(p);
  return p;
}

Buffer *Device::Resolve(GpuVa va, uint64_t *offset) const {
  const uint32_t id = static_cast<uint32_t>(va >> 40);
  *offset = va & ((1ull << 40) - 1);
  std::lock_guard<std::mutex> lock(mutex_);
  if (id == 0 || id > buffers_.size()) return nullptr;
  return buffers_[id - 1];
}

VkDescriptorSet Device::GetSet(RootSignature *sig, const uint32_t *ids, int count) {
  std::string key(reinterpret_cast<const char *>(&sig), sizeof(sig));
  key.append(reinterpret_cast<const char *>(ids), sizeof(uint32_t) * count);
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = sets_.find(key);
  if (it != sets_.end()) return it->second;

  VkDescriptorSet set = VK_NULL_HANDLE;
  for (int attempt = 0; attempt < 2 && !set; ++attempt) {
    if (pools_.empty() || attempt == 1) {
      VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kSetsPerPool * 8},
                                       {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, kSetsPerPool * 4}};
      VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
      pi.maxSets = kSetsPerPool;
      pi.poolSizeCount = 2;
      pi.pPoolSizes = sizes;
      VkDescriptorPool pool;
      if (fn_.vkCreateDescriptorPool(device_, &pi, nullptr, &pool) != VK_SUCCESS) return VK_NULL_HANDLE;
      pools_.push_back(pool);
    }
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = pools_.back();
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &sig->set_layout;
    if (fn_.vkAllocateDescriptorSets(device_, &ai, &set) != VK_SUCCESS) set = VK_NULL_HANDLE;
  }
  if (!set) return VK_NULL_HANDLE;

  VkDescriptorBufferInfo infos[kMaxSlots];
  VkWriteDescriptorSet writes[kMaxSlots];
  for (int i = 0; i < count; ++i) {
    Buffer *b = buffers_[ids[i] - 1];
    const bool storage = i < sig->srv + sig->uav;
    infos[i].buffer = b->buffer_;
    infos[i].offset = 0;
    if (storage) {
      infos[i].range = b->size_;  // CreateBuffer keeps sizes within maxStorageBufferRange
    } else {
      infos[i].range = cbv_range_ < b->size_ ? cbv_range_ : b->size_;
    }
    writes[i] = VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    writes[i].dstSet = set;
    writes[i].dstBinding = static_cast<uint32_t>(i);
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = storage ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    writes[i].pBufferInfo = &infos[i];
  }
  fn_.vkUpdateDescriptorSets(device_, static_cast<uint32_t>(count), writes, 0, nullptr);
  sets_.emplace(key, set);
  return set;
}

VkResult Device::Submit(VkCommandBuffer cb, VkFence fence) {
  VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  si.commandBufferCount = 1;
  si.pCommandBuffers = &cb;
  std::mutex *m = ci_.queue_mutex ? ci_.queue_mutex : &local_queue_mutex_;
  std::lock_guard<std::mutex> lock(*m);
  return fn_.vkQueueSubmit(ci_.queue, 1, &si, fence);
}

bool Device::RunOnce(const std::function<void(VkCommandBuffer)> &record) {
  VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pi.queueFamilyIndex = ci_.queue_family_index;
  VkCommandPool pool;
  if (fn_.vkCreateCommandPool(device_, &pi, nullptr, &pool) != VK_SUCCESS) return false;
  VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  ai.commandPool = pool;
  ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  ai.commandBufferCount = 1;
  VkCommandBuffer cb;
  fn_.vkAllocateCommandBuffers(device_, &ai, &cb);
  VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  fn_.vkBeginCommandBuffer(cb, &bi);
  record(cb);
  fn_.vkEndCommandBuffer(cb);
  VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VkFence fence;
  fn_.vkCreateFence(device_, &fi, nullptr, &fence);
  bool ok = Submit(cb, fence) == VK_SUCCESS &&
            fn_.vkWaitForFences(device_, 1, &fence, VK_TRUE, 10ull * 1000 * 1000 * 1000) == VK_SUCCESS;
  fn_.vkDestroyFence(device_, fence, nullptr);
  fn_.vkDestroyCommandPool(device_, pool, nullptr);
  return ok;
}

// ---------------------------------------------------------------------------

CommandList::~CommandList() { Release(); }

bool CommandList::Init(Device *dev, size_t inline_ring_bytes) {
  dev_ = dev;
  const DeviceFns &f = dev->fn();
  VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pi.queueFamilyIndex = dev->queue_family();
  if (f.vkCreateCommandPool(dev->vk(), &pi, nullptr, &pool_) != VK_SUCCESS) return false;
  VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  ai.commandPool = pool_;
  ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  ai.commandBufferCount = 1;
  if (f.vkAllocateCommandBuffers(dev->vk(), &ai, &cb_) != VK_SUCCESS) return false;
  VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  if (f.vkCreateFence(dev->vk(), &fi, nullptr, &fence_) != VK_SUCCESS) return false;
  ring_ = dev->CreateBuffer(inline_ring_bytes + dev->cbv_range(), MemType::DeviceUpload, "inline-constants");
  if (!ring_ || !ring_->host_ptr()) return false;
  if (dev->timestamps()) {
    VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = static_cast<uint32_t>(dev->max_markers());
    if (f.vkCreateQueryPool(dev->vk(), &qi, nullptr, &queries_) != VK_SUCCESS) return false;
  }
  return true;
}

void CommandList::Release() {
  if (!dev_) return;
  const DeviceFns &f = dev_->fn();
  if (submitted_) Wait();
  if (queries_) f.vkDestroyQueryPool(dev_->vk(), queries_, nullptr);
  if (fence_) f.vkDestroyFence(dev_->vk(), fence_, nullptr);
  if (pool_) f.vkDestroyCommandPool(dev_->vk(), pool_, nullptr);
  if (ring_) dev_->DestroyBuffer(ring_);
  queries_ = VK_NULL_HANDLE;
  fence_ = VK_NULL_HANDLE;
  pool_ = VK_NULL_HANDLE;
  ring_ = nullptr;
  dev_ = nullptr;
}

void CommandList::Begin() {
  const DeviceFns &f = dev_->fn();
  if (submitted_) Wait();
  f.vkResetCommandPool(dev_->vk(), pool_, 0);
  VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  f.vkBeginCommandBuffer(cb_, &bi);
  ring_ptr_ = 0;
  sig_ = nullptr;
  pipe_ = nullptr;
  bound_pipe_ = nullptr;
  memset(slots_, 0, sizeof(slots_));
  marker_stages_.clear();
  dispatches_ = 0;
  barriers_ = 0;
  transfer_dirty_ = false;
  if (queries_) f.vkCmdResetQueryPool(cb_, queries_, 0, static_cast<uint32_t>(dev_->max_markers()));
}

void CommandList::End() { dev_->fn().vkEndCommandBuffer(cb_); }

VkResult CommandList::Submit() {
  const DeviceFns &f = dev_->fn();
  f.vkResetFences(dev_->vk(), 1, &fence_);
  VkResult r = dev_->Submit(cb_, fence_);
  submitted_ = r == VK_SUCCESS;
  return r;
}

bool CommandList::Wait() {
  if (!submitted_) return true;
  VkResult r;
  do {
    r = dev_->fn().vkWaitForFences(dev_->vk(), 1, &fence_, VK_TRUE, 5ull * 1000 * 1000 * 1000);
    if (r == VK_TIMEOUT) fprintf(stderr, "av1vk: fence wait > 5 s\n");
  } while (r == VK_TIMEOUT);
  submitted_ = false;
  if (r != VK_SUCCESS) {
    fprintf(stderr, "av1vk: fence wait failed (%d), device lost?\n", r);
    return false;
  }
  return true;
}

void CommandList::SetComputeRootSignature(RootSignature *sig) {
  sig_ = sig;
  memset(slots_, 0, sizeof(slots_));
}

void CommandList::SetPipelineState(Pipeline *p) { pipe_ = p; }

void CommandList::SetView(uint32_t slot, GpuVa va) {
  uint64_t offset = 0;
  Buffer *b = dev_->Resolve(va, &offset);
  if (!b || slot >= static_cast<uint32_t>(kMaxSlots)) {
    fprintf(stderr, "av1vk: bad root view slot %u va %llx\n", slot, static_cast<unsigned long long>(va));
    abort();
  }
  slots_[slot].buffer = b->id();
  slots_[slot].offset = offset;
}

void CommandList::SetComputeRoot32BitConstants(uint32_t slot, uint32_t count, const void *data, uint32_t first) {
  (void)slot;
  if (first + count > 16) abort();
  memcpy(inline_ + first, data, count * 4);
}

void CommandList::Dispatch(uint32_t x, uint32_t y, uint32_t z) {
  const DeviceFns &f = dev_->fn();
  if (!sig_ || !pipe_) {
    fprintf(stderr, "av1vk: dispatch without signature/pipeline\n");
    abort();
  }
  if (pipe_->sig != sig_) {
    fprintf(stderr, "av1vk: pipeline %s used with a different root signature\n", pipe_->name.c_str());
    abort();
  }
  const uint32_t *maxc = dev_->limits().maxComputeWorkGroupCount;
  if (x > maxc[0] || y > maxc[1] || z > maxc[2]) {
    fprintf(stderr, "av1vk: %s dispatch %ux%ux%u over the device limit\n", pipe_->name.c_str(), x, y, z);
    abort();
  }
  if (!x || !y || !z) return;
  if (transfer_dirty_) {
    // a copy read the frame pool; order it before compute writes again
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    f.vkCmdPipelineBarrier(cb_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0,
                           nullptr, 0, nullptr);
    transfer_dirty_ = false;
  }
  const int nstorage = sig_->srv + sig_->uav;
  uint32_t ids[kMaxSlots];
  uint32_t dyn[kMaxSlots];
  int ndyn = 0;
  for (int i = 0; i < sig_->slots; ++i) {
    const bool is_inline = sig_->inline_count && i == sig_->slots - 1;
    if (is_inline) {
      const size_t align = dev_->limits().minUniformBufferOffsetAlignment;
      const size_t bytes = AlignUp(static_cast<size_t>(sig_->inline_count) * 4, align ? align : 16);
      if (ring_ptr_ + bytes > ring_->size() - dev_->cbv_range()) {
        fprintf(stderr, "av1vk: inline-constant ring full\n");
        abort();
      }
      memcpy(static_cast<uint8_t *>(ring_->host_ptr()) + ring_ptr_, inline_, sig_->inline_count * 4);
      ids[i] = ring_->id();
      dyn[ndyn++] = static_cast<uint32_t>(ring_ptr_);
      ring_ptr_ += bytes;
      continue;
    }
    if (slots_[i].buffer == 0) {
      ids[i] = dev_->dummy()->id();
      if (i >= nstorage) dyn[ndyn++] = 0;
      continue;
    }
    ids[i] = slots_[i].buffer;
    if (i < nstorage) {
      if (slots_[i].offset != 0) {
        fprintf(stderr, "av1vk: storage view at offset %llu not supported\n",
                static_cast<unsigned long long>(slots_[i].offset));
        abort();
      }
    } else {
      dyn[ndyn++] = static_cast<uint32_t>(slots_[i].offset);
    }
  }
  VkDescriptorSet set = dev_->GetSet(sig_, ids, sig_->slots);
  if (!set) {
    fprintf(stderr, "av1vk: descriptor set allocation failed\n");
    abort();
  }
  if (bound_pipe_ != pipe_) {
    f.vkCmdBindPipeline(cb_, VK_PIPELINE_BIND_POINT_COMPUTE, pipe_->pipeline);
    bound_pipe_ = pipe_;
  }
  f.vkCmdBindDescriptorSets(cb_, VK_PIPELINE_BIND_POINT_COMPUTE, sig_->layout, 0, 1, &set,
                            static_cast<uint32_t>(ndyn), dyn);
  f.vkCmdDispatch(cb_, x, y, z);
  ++dispatches_;
  if (dev_->barrier_all()) UavBarrier();
  if (dev_->sync_each()) {
    fprintf(stderr, "av1vk: dispatch %s %ux%ux%u ...", pipe_->name.c_str(), x, y, z);
    f.vkEndCommandBuffer(cb_);
    Submit();
    const bool ok = Wait();
    fprintf(stderr, " %s\n", ok ? "done" : "FAILED");
    // debug: AV1VK_DUMP_DIR=dir also writes the first UAV buffer after each dispatch
    if (const char *dir = getenv("AV1VK_DUMP_DIR")) {
      static int seq = 0;
      Buffer *b = dev_->buffer(slots_[sig_->srv].buffer);
      const char *match = getenv("AV1VK_DUMP_MATCH");  // only pipelines whose name contains this
      if (b && b->host_ptr() && (!match || pipe_->name.find(match) != std::string::npos)) {
        char path[512];
        if (getenv("AV1VK_DUMP_LAST"))  // keep one file per pipeline name (big frames)
          snprintf(path, sizeof(path), "%s/last_%s.bin", dir, pipe_->name.c_str());
        else
          snprintf(path, sizeof(path), "%s/d%04d_%s.bin", dir, seq, pipe_->name.c_str());
        if (FILE *fp = fopen(path, "wb")) {
          fwrite(b->host_ptr(), 1, b->size(), fp);
          fclose(fp);
        }
      }
      ++seq;
    }
    f.vkResetCommandPool(dev_->vk(), pool_, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    f.vkBeginCommandBuffer(cb_, &bi);
    bound_pipe_ = nullptr;
  }
}

void CommandList::UavBarrier() {
  VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
  mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
  dev_->fn().vkCmdPipelineBarrier(cb_, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
                                  1, &mb, 0, nullptr, 0, nullptr);
  ++barriers_;
}

void CommandList::CopyBufferRegion(Buffer *dst, uint64_t dst_offset, Buffer *src, uint64_t src_offset,
                                   uint64_t size) {
  const DeviceFns &f = dev_->fn();
  VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
  mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
  f.vkCmdPipelineBarrier(cb_, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0,
                         nullptr, 0, nullptr);
  VkBufferCopy c{src_offset, dst_offset, size};
  f.vkCmdCopyBuffer(cb_, src->handle(), dst->handle(), 1, &c);
  mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
  f.vkCmdPipelineBarrier(cb_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0,
                         nullptr);
  transfer_dirty_ = true;
}

void CommandList::Marker(int stage) {
  if (!queries_) return;
  const int n = static_cast<int>(marker_stages_.size());
  if (n >= dev_->max_markers()) return;
  dev_->fn().vkCmdWriteTimestamp(cb_, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queries_, static_cast<uint32_t>(n));
  marker_stages_.push_back(stage);
}

int CommandList::ReadMarkers(int *stages, double *ms, int max) {
  const int n = static_cast<int>(marker_stages_.size());
  if (!queries_ || n < 2) return 0;
  std::vector<uint64_t> t(n);
  if (dev_->fn().vkGetQueryPoolResults(dev_->vk(), queries_, 0, static_cast<uint32_t>(n), n * sizeof(uint64_t),
                                       t.data(), sizeof(uint64_t),
                                       VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) != VK_SUCCESS)
    return 0;
  int out = 0;
  const double period_ms = dev_->timestamp_period() * 1e-6;
  for (int i = 1; i < n && out < max; ++i, ++out) {
    stages[out] = marker_stages_[i];
    ms[out] = static_cast<double>(t[i] - t[i - 1]) * period_ms;
  }
  return out;
}

}  // namespace av1vk

// h264vk backend: buffers, pipelines, per-picture command buffers.
// SPDX-License-Identifier: BSD-2-Clause
#include "h264vk.h"

#include <chrono>
#include <cstdlib>
#include <cstring>

namespace h264vk {

namespace {
constexpr int kBindings = 7;
const char *kPipeNames[kPipeCount] = {"inter", "intra", "deblock"};
double NowMs() {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace

bool Backend::Init(const DeviceCreateInfo &ci, std::string &error) {
  ci_ = ci;
#define H264VK_INSTANCE_FN(name) fn_.name = reinterpret_cast<PFN_##name>(ci.gipa(ci.instance, #name));
#define H264VK_FN(name)
#include "h264vk_fns.inc"
#undef H264VK_FN
#define H264VK_INSTANCE_FN(name)
#define H264VK_FN(name) fn_.name = reinterpret_cast<PFN_##name>(fn_.vkGetDeviceProcAddr(ci.device, #name));
#include "h264vk_fns.inc"
#undef H264VK_FN
  VkPhysicalDeviceProperties props;
  fn_.vkGetPhysicalDeviceProperties(ci.phys, &props);
  fn_.vkGetPhysicalDeviceMemoryProperties(ci.phys, &memprops_);
  device_name_ = props.deviceName;
  max_storage_ = props.limits.maxStorageBufferRange;
  ts_period_ns_ = props.limits.timestampPeriod;
  uint32_t qn = 0;
  fn_.vkGetPhysicalDeviceQueueFamilyProperties(ci.phys, &qn, nullptr);
  std::vector<VkQueueFamilyProperties> q(qn);
  fn_.vkGetPhysicalDeviceQueueFamilyProperties(ci.phys, &qn, q.data());
  timestamps_ = ci.timing && ci.family < qn && q[ci.family].timestampValidBits > 0;

  VkDescriptorSetLayoutBinding b[kBindings];
  for (int i = 0; i < kBindings; ++i) {
    b[i] = {};
    b[i].binding = i;
    b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b[i].descriptorCount = 1;
    b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
  }
  VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  dl.bindingCount = kBindings;
  dl.pBindings = b;
  if (fn_.vkCreateDescriptorSetLayout(ci.device, &dl, nullptr, &set_layout_) != VK_SUCCESS) {
    error = "vkCreateDescriptorSetLayout failed";
    return false;
  }
  VkPushConstantRange pr{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push)};
  VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pl.setLayoutCount = 1;
  pl.pSetLayouts = &set_layout_;
  pl.pushConstantRangeCount = 1;
  pl.pPushConstantRanges = &pr;
  if (fn_.vkCreatePipelineLayout(ci.device, &pl, nullptr, &layout_) != VK_SUCCESS) {
    error = "vkCreatePipelineLayout failed";
    return false;
  }
  for (int p = 0; p < kPipeCount; ++p) {
    std::vector<uint32_t> words;
    if (!ci.load_spirv || !ci.load_spirv(kPipeNames[p], words) || words.empty()) {
      error = std::string("cannot load SPIR-V for ") + kPipeNames[p];
      return false;
    }
    VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    sm.codeSize = words.size() * 4;
    sm.pCode = words.data();
    VkShaderModule mod;
    if (fn_.vkCreateShaderModule(ci.device, &sm, nullptr, &mod) != VK_SUCCESS) {
      error = std::string("vkCreateShaderModule failed for ") + kPipeNames[p];
      return false;
    }
    VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cp.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cp.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cp.stage.module = mod;
    cp.stage.pName = "main";
    cp.layout = layout_;
    VkResult r = fn_.vkCreateComputePipelines(ci.device, VK_NULL_HANDLE, 1, &cp, nullptr, &pipes_[p]);
    fn_.vkDestroyShaderModule(ci.device, mod, nullptr);
    if (r != VK_SUCCESS) {
      error = std::string("vkCreateComputePipelines failed for ") + kPipeNames[p];
      return false;
    }
  }
  const int nf = ci.frames_in_flight < 1 ? 1 : ci.frames_in_flight;
  VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, uint32_t(kBindings * nf)};
  VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  dp.maxSets = nf;
  dp.poolSizeCount = 1;
  dp.pPoolSizes = &ps;
  if (fn_.vkCreateDescriptorPool(ci.device, &dp, nullptr, &dpool_) != VK_SUCCESS) {
    error = "vkCreateDescriptorPool failed";
    return false;
  }
  VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  cpi.queueFamilyIndex = ci.family;
  if (fn_.vkCreateCommandPool(ci.device, &cpi, nullptr, &cpool_) != VK_SUCCESS) {
    error = "vkCreateCommandPool failed";
    return false;
  }
  if (timestamps_) {
    VkQueryPoolCreateInfo qp{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qp.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qp.queryCount = uint32_t(nf * (kStageCount + 1));
    if (fn_.vkCreateQueryPool(ci.device, &qp, nullptr, &queries_) != VK_SUCCESS) timestamps_ = false;
  }
  frames_.resize(nf);
  for (int i = 0; i < nf; ++i) {
    Frame &f = frames_[i];
    f.index = i;
    VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ca.commandPool = cpool_;
    ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ca.commandBufferCount = 1;
    VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = dpool_;
    da.descriptorSetCount = 1;
    da.pSetLayouts = &set_layout_;
    if (fn_.vkAllocateCommandBuffers(ci.device, &ca, &f.cmd) != VK_SUCCESS ||
        fn_.vkCreateFence(ci.device, &fc, nullptr, &f.fence) != VK_SUCCESS ||
        fn_.vkAllocateDescriptorSets(ci.device, &da, &f.set) != VK_SUCCESS) {
      error = "frame context allocation failed";
      return false;
    }
  }
  return true;
}

void Backend::Destroy() {
  if (!ci_.device) return;
  WaitIdle();
  for (Frame &f : frames_) {
    DestroyBuffer(f.mb);
    DestroyBuffer(f.coef);
    DestroyBuffer(f.slices);
    DestroyBuffer(f.lists);
    DestroyBuffer(f.edges);
    DestroyBuffer(f.dq);
    if (f.fence) fn_.vkDestroyFence(ci_.device, f.fence, nullptr);
  }
  frames_.clear();
  DestroyBuffer(pool_);
  if (queries_) fn_.vkDestroyQueryPool(ci_.device, queries_, nullptr);
  if (cpool_) fn_.vkDestroyCommandPool(ci_.device, cpool_, nullptr);
  if (dpool_) fn_.vkDestroyDescriptorPool(ci_.device, dpool_, nullptr);
  for (VkPipeline &p : pipes_)
    if (p) fn_.vkDestroyPipeline(ci_.device, p, nullptr);
  if (layout_) fn_.vkDestroyPipelineLayout(ci_.device, layout_, nullptr);
  if (set_layout_) fn_.vkDestroyDescriptorSetLayout(ci_.device, set_layout_, nullptr);
  ci_.device = VK_NULL_HANDLE;
}

bool Backend::CreateBuffer(size_t bytes, bool device_pref, Buffer &b, std::string &error) {
  bytes = (bytes + 255) & ~size_t(255);
  if (bytes > max_storage_ && !getenv("H264VK_IGNORE_STORAGE_LIMIT")) {
    error = "buffer of " + std::to_string(bytes) + " bytes exceeds maxStorageBufferRange " +
            std::to_string(max_storage_) + " (test-only override: H264VK_IGNORE_STORAGE_LIMIT=1)";
    return false;
  }
  VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bi.size = bytes;
  bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  if (fn_.vkCreateBuffer(ci_.device, &bi, nullptr, &b.buffer) != VK_SUCCESS) {
    error = "vkCreateBuffer failed";
    return false;
  }
  VkMemoryRequirements req;
  fn_.vkGetBufferMemoryRequirements(ci_.device, b.buffer, &req);
  const VkMemoryPropertyFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  int type = -1;
  for (int pass = device_pref ? 0 : 1; pass < 2 && type < 0; ++pass) {
    VkMemoryPropertyFlags want = pass == 0 ? (host | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) : host;
    for (uint32_t i = 0; i < memprops_.memoryTypeCount; ++i)
      if ((req.memoryTypeBits & (1u << i)) && (memprops_.memoryTypes[i].propertyFlags & want) == want) {
        type = int(i);
        break;
      }
  }
  if (type < 0) {
    error = "no host-visible coherent memory type";
    return false;
  }
  VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ai.allocationSize = req.size;
  ai.memoryTypeIndex = uint32_t(type);
  if (fn_.vkAllocateMemory(ci_.device, &ai, nullptr, &b.memory) != VK_SUCCESS) {
    error = "vkAllocateMemory failed (" + std::to_string(req.size) + " bytes)";
    fn_.vkDestroyBuffer(ci_.device, b.buffer, nullptr);
    b.buffer = VK_NULL_HANDLE;
    return false;
  }
  fn_.vkBindBufferMemory(ci_.device, b.buffer, b.memory, 0);
  fn_.vkMapMemory(ci_.device, b.memory, 0, VK_WHOLE_SIZE, 0, &b.host);
  b.size = bytes;
  return true;
}

void Backend::DestroyBuffer(Buffer &b) {
  if (b.buffer) fn_.vkDestroyBuffer(ci_.device, b.buffer, nullptr);
  if (b.memory) fn_.vkFreeMemory(ci_.device, b.memory, nullptr);
  b = Buffer();
}

void Backend::UpdateSet(Frame &f) {
  Buffer *bufs[kBindings] = {&pool_, &f.mb, &f.coef, &f.slices, &f.lists, &f.edges, &f.dq};
  VkDescriptorBufferInfo info[kBindings];
  VkWriteDescriptorSet w[kBindings];
  int n = 0;
  for (int i = 0; i < kBindings; ++i) {
    if (!bufs[i]->buffer) continue;
    info[n] = {bufs[i]->buffer, 0, VK_WHOLE_SIZE};
    w[n] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w[n].dstSet = f.set;
    w[n].dstBinding = uint32_t(i);
    w[n].descriptorCount = 1;
    w[n].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w[n].pBufferInfo = &info[n];
    ++n;
  }
  fn_.vkUpdateDescriptorSets(ci_.device, uint32_t(n), w, 0, nullptr);
}

bool Backend::EnsurePool(uint32_t mbw, uint32_t mbh, uint32_t slots, std::string &error) {
  const uint32_t words = mbw * 16 * mbh * 16 * 3 / 2 / 4;
  if (mbw == mbw_ && mbh == mbh_ && slots <= slots_) return true;
  WaitIdle();
  Buffer nb;
  if (!CreateBuffer(size_t(words) * 4 * slots, true, nb, error)) return false;
  if (pool_.buffer && mbw == mbw_ && mbh == mbh_)
    memcpy(nb.host, pool_.host, size_t(slot_words_) * 4 * slots_);
  DestroyBuffer(pool_);
  pool_ = nb;
  mbw_ = mbw;
  mbh_ = mbh;
  slots_ = slots;
  slot_words_ = words;
  for (Frame &f : frames_) UpdateSet(f);
  return true;
}

bool Backend::EnsureFrames(uint32_t mbs, std::string &error) {
  if (mbs <= frame_mbs_) return true;
  WaitIdle();
  for (Frame &f : frames_) {
    DestroyBuffer(f.mb);
    DestroyBuffer(f.coef);
    DestroyBuffer(f.lists);
    DestroyBuffer(f.edges);
    if (!CreateBuffer(size_t(mbs) * 48 * 4, false, f.mb, error) ||
        !CreateBuffer(size_t(mbs) * 200 * 4, false, f.coef, error) ||
        !CreateBuffer(size_t(mbs) * 4 * 4 + 4096, false, f.lists, error) ||
        !CreateBuffer(size_t(mbs) * 24 * 3 * 4, false, f.edges, error))
      return false;
    if (!f.slices.buffer && !CreateBuffer(1 << 20, false, f.slices, error)) return false;
    if (!f.dq.buffer && !CreateBuffer(4 * 24960 * 4, false, f.dq, error)) return false;
    UpdateSet(f);
  }
  frame_mbs_ = mbs;
  return true;
}

bool Backend::GrowFrameBuffer(Frame &f, Buffer Frame::*which, size_t bytes, std::string &error) {
  Buffer &old = f.*which;
  if (bytes <= old.size) return true;
  Buffer nb;
  if (!CreateBuffer(bytes + bytes / 2, false, nb, error)) return false;
  if (old.host) memcpy(nb.host, old.host, old.size);
  DestroyBuffer(old);
  old = nb;
  UpdateSet(f);
  return true;
}

void Backend::Collect(Frame &f) {
  if (!f.pending) return;
  double t0 = NowMs();
  fn_.vkWaitForFences(ci_.device, 1, &f.fence, VK_TRUE, UINT64_MAX);
  stats_.gpu_wait_ms += NowMs() - t0;
  f.pending = false;
  if (timestamps_) {
    uint64_t ts[kStageCount + 1];
    if (fn_.vkGetQueryPoolResults(ci_.device, queries_, uint32_t(f.index * (kStageCount + 1)), kStageCount + 1,
                                  sizeof(ts), ts, sizeof(uint64_t),
                                  VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS)
      for (int s = 0; s < kStageCount; ++s) stats_.stage_ms[s] += double(ts[s + 1] - ts[s]) * ts_period_ns_ * 1e-6;
  }
}

Frame &Backend::Acquire() {
  Frame &f = frames_[next_frame_];
  next_frame_ = (next_frame_ + 1) % int(frames_.size());
  Collect(f);
  return f;
}

bool Backend::Submit(Frame &f, const Push &push, const std::vector<Dispatch> &d,
                     const int stage_start[kStageCount], std::string &error) {
  fn_.vkResetCommandBuffer(f.cmd, 0);
  VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  fn_.vkBeginCommandBuffer(f.cmd, &bi);
  VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
  mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT;
  mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
  // Orders this picture after every earlier submission (references).
  fn_.vkCmdPipelineBarrier(f.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT,
                           VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
  const uint32_t q0 = uint32_t(f.index * (kStageCount + 1));
  if (timestamps_) {
    fn_.vkCmdResetQueryPool(f.cmd, queries_, q0, kStageCount + 1);
    fn_.vkCmdWriteTimestamp(f.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, queries_, q0);
  }
  fn_.vkCmdBindDescriptorSets(f.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1, &f.set, 0, nullptr);
  int bound = -1;
  int stage = 1;  // next stage whose start timestamp is due
  for (size_t i = 0; i < d.size(); ++i) {
    for (; stage < kStageCount && stage_start[stage] <= int(i); ++stage)
      if (timestamps_) fn_.vkCmdWriteTimestamp(f.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, queries_, q0 + stage);
    if (int(d[i].pipe) != bound) {
      fn_.vkCmdBindPipeline(f.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipes_[d[i].pipe]);
      bound = int(d[i].pipe);
    }
    Push p = push;
    p.list_off = d[i].list_off;
    fn_.vkCmdPushConstants(f.cmd, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push), &p);
    fn_.vkCmdDispatch(f.cmd, d[i].groups, 1, 1);
    stats_.dispatches++;
    // the last dispatch is followed by the host barrier below
    if (d[i].barrier || i + 1 == d.size()) {
      mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
      fn_.vkCmdPipelineBarrier(f.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
                               &mb, 0, nullptr, 0, nullptr);
      stats_.barriers++;
    }
  }
  if (timestamps_)
    for (; stage <= kStageCount; ++stage)
      fn_.vkCmdWriteTimestamp(f.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, queries_, q0 + stage);
  mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
  fn_.vkCmdPipelineBarrier(f.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0,
                           nullptr, 0, nullptr);
  fn_.vkEndCommandBuffer(f.cmd);
  fn_.vkResetFences(ci_.device, 1, &f.fence);
  VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  si.commandBufferCount = 1;
  si.pCommandBuffers = &f.cmd;
  if (fn_.vkQueueSubmit(ci_.queue, 1, &si, f.fence) != VK_SUCCESS) {
    error = "vkQueueSubmit failed";
    return false;
  }
  f.pending = true;
  f.seq = ++seq_;
  stats_.pictures++;
  return true;
}

void Backend::Wait(uint64_t seq) {
  if (seq == 0) return;
  for (Frame &f : frames_)
    if (f.pending && f.seq <= seq) Collect(f);
}

void Backend::WaitIdle() {
  for (Frame &f : frames_) Collect(f);
}

}  // namespace h264vk

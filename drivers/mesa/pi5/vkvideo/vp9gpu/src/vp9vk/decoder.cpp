// vp9gpu decoder backend: libvpx hooks -> FrameWork records -> one Vulkan
// command buffer per coded frame (inter prediction, inverse transforms,
// intra wavefront, loop-filter wavefront).
// SPDX-License-Identifier: BSD-3-Clause
#include "vp9vk/decoder.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#include "vp9vk/capture_internal.h"
#include "vpx/vp8dx.h"
#include "vpx/vpx_decoder.h"

namespace vp9gpu {
namespace {

using Clock = std::chrono::steady_clock;
double Ms(Clock::time_point a, Clock::time_point b) {
  return std::chrono::duration<double, std::milli>(b - a).count();
}

#define VP9GPU_DEVICE_FNS(X)                                                                   \
  X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory)  \
  X(vkFreeMemory) X(vkBindBufferMemory) X(vkMapMemory) X(vkCreateShaderModule)                \
  X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout)    \
  X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateComputePipelines)           \
  X(vkDestroyPipeline) X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool)                  \
  X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) X(vkCreateCommandPool)               \
  X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer)                \
  X(vkEndCommandBuffer) X(vkResetCommandBuffer) X(vkCmdBindPipeline)                         \
  X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) X(vkCmdDispatch) X(vkCmdPipelineBarrier)  \
  X(vkCmdResetQueryPool) X(vkCmdWriteTimestamp) X(vkCreateQueryPool) X(vkDestroyQueryPool)   \
  X(vkGetQueryPoolResults) X(vkQueueSubmit) X(vkCreateFence) X(vkDestroyFence)               \
  X(vkWaitForFences) X(vkResetFences) X(vkDeviceWaitIdle)

struct Fns {
#define DECL(n) PFN_##n n = nullptr;
  VP9GPU_DEVICE_FNS(DECL)
#undef DECL
};

struct Buf {
  VkBuffer buf = VK_NULL_HANDLE;
  VkDeviceMemory mem = VK_NULL_HANDLE;
  void *map = nullptr;
  VkDeviceSize size = 0;
};

struct Slot {
  Buf buf;
  int width = 0, height = 0, aw = 0, ah = 0, ss_x = 0, ss_y = 0, bd = 0;
  PlaneGeom pg[3] = {};
  bool valid = false;
};

enum Prog { kInter, kTx4, kTx8, kTx16, kTx32, kIntra, kLf, kProgs };
const char *kProgNames[kProgs] = {"inter", "tx4", "tx8", "tx16", "tx32", "intra", "lf"};

enum Bind { kCur, kRef0, kRef1, kRef2, kParams, kInterRecs, kTxRecs, kCoefs, kResid, kIntraRecs,
            kChains, kLfCells, kStepList, kBindings };

struct Params {
  int32_t bd, pix_max, ss_x, ss_y;
  PlaneGeom pl[3];
  PlaneGeom rpl[9];
  uint32_t lf_thr[64];
  int32_t kernels[4 * 16 * 8];
};

struct Push {
  uint32_t base, count, arg0, arg1;
};

}  // namespace

struct Decoder::Impl {
  DeviceInfo dev;
  Fns f;
  VkPhysicalDeviceMemoryProperties memprops{};
  double ts_period = 1;
  bool timing = false;
  VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkPipeline pipes[2][kProgs] = {};
  VkDescriptorPool dpool = VK_NULL_HANDLE;
  VkDescriptorSet dset = VK_NULL_HANDLE;
  VkCommandPool cpool = VK_NULL_HANDLE;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  VkQueryPool qpool = VK_NULL_HANDLE;
  Buf bufs[kBindings];  // per-frame inputs (kCur..kRef2 unused)
  Slot slots[FRAME_BUFFERS];

  vpx_codec_ctx_t codec{};
  bool codec_open = false;
  vp9_gpu_hooks hooks{};
  FrameWork fw;
  std::string hook_error;
  const std::function<void(const OutputFrame &)> *on_frame = nullptr;
  Stats stats;
  Clock::time_point parse_start;
  double gpu_side_ms = 0;  // time spent in the GPU path inside the decode call
  int last_shown = -1;     // frame buffer shown by the last frame of the packet

  ~Impl();
  bool Alloc(Buf &b, VkDeviceSize size, std::string &error);
  void Free(Buf &b);
  bool Ensure(Buf &b, VkDeviceSize size, std::string &error);
  bool LoadPipelines(const std::string &dir, std::string &error);
  bool EnsureSlot(int idx, VP9_COMMON *cm, std::string &error);
  bool RunGpu(std::string &error);
  void Output(int idx);

  static Impl *Self(vp9_gpu_hooks *h) { return static_cast<Impl *>(h->user); }
  static void HookTilesBegin(vp9_gpu_hooks *h, VP9Decoder *pbi);
  static void HookBlock(vp9_gpu_hooks *h, VP9Decoder *pbi, TileWorkerData *twd, int mi_row,
                        int mi_col, int bsize, int bwl, int bhl);
  static void HookTilesEnd(vp9_gpu_hooks *h, VP9Decoder *pbi);
  static void HookFrameDone(vp9_gpu_hooks *h, VP9Decoder *pbi);
};

Decoder::Impl::~Impl() {
  if (codec_open) vpx_codec_destroy(&codec);
  if (!dev.device) return;
  f.vkDeviceWaitIdle(dev.device);
  for (auto &s : slots) Free(s.buf);
  for (auto &b : bufs) Free(b);
  if (qpool) f.vkDestroyQueryPool(dev.device, qpool, nullptr);
  if (fence) f.vkDestroyFence(dev.device, fence, nullptr);
  if (cpool) f.vkDestroyCommandPool(dev.device, cpool, nullptr);
  if (dpool) f.vkDestroyDescriptorPool(dev.device, dpool, nullptr);
  for (auto &v : pipes)
    for (VkPipeline p : v)
      if (p) f.vkDestroyPipeline(dev.device, p, nullptr);
  if (layout) f.vkDestroyPipelineLayout(dev.device, layout, nullptr);
  if (dsl) f.vkDestroyDescriptorSetLayout(dev.device, dsl, nullptr);
}

bool Decoder::Impl::Alloc(Buf &b, VkDeviceSize size, std::string &error) {
  VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bci.size = size;
  bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
  if (f.vkCreateBuffer(dev.device, &bci, nullptr, &b.buf) != VK_SUCCESS) {
    error = "vkCreateBuffer failed";
    return false;
  }
  VkMemoryRequirements req;
  f.vkGetBufferMemoryRequirements(dev.device, b.buf, &req);
  const VkMemoryPropertyFlags want =
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  int type = -1;
  for (int pass = 0; pass < 2 && type < 0; ++pass) {
    for (uint32_t i = 0; i < memprops.memoryTypeCount; ++i) {
      const VkMemoryPropertyFlags fl = memprops.memoryTypes[i].propertyFlags;
      if (!(req.memoryTypeBits & (1u << i)) || (fl & want) != want) continue;
      if (pass == 0 && !(fl & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) continue;
      type = int(i);
      break;
    }
  }
  if (type < 0) {
    error = "no host-visible coherent memory type";
    return false;
  }
  VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  mai.allocationSize = req.size;
  mai.memoryTypeIndex = uint32_t(type);
  if (f.vkAllocateMemory(dev.device, &mai, nullptr, &b.mem) != VK_SUCCESS) {
    error = "vkAllocateMemory failed (" + std::to_string(req.size) + " bytes)";
    return false;
  }
  f.vkBindBufferMemory(dev.device, b.buf, b.mem, 0);
  f.vkMapMemory(dev.device, b.mem, 0, VK_WHOLE_SIZE, 0, &b.map);
  b.size = size;
  return true;
}

void Decoder::Impl::Free(Buf &b) {
  if (b.buf) f.vkDestroyBuffer(dev.device, b.buf, nullptr);
  if (b.mem) f.vkFreeMemory(dev.device, b.mem, nullptr);
  b = Buf{};
}

bool Decoder::Impl::Ensure(Buf &b, VkDeviceSize size, std::string &error) {
  size = std::max<VkDeviceSize>(size, 256);
  if (b.size >= size) return true;
  f.vkDeviceWaitIdle(dev.device);
  Free(b);
  VkDeviceSize s = 1 << 16;
  while (s < size) s <<= 1;
  return Alloc(b, s, error);
}

bool Decoder::Impl::LoadPipelines(const std::string &dir, std::string &error) {
  VkDescriptorSetLayoutBinding b[kBindings];
  for (int i = 0; i < kBindings; ++i) {
    b[i] = VkDescriptorSetLayoutBinding{};
    b[i].binding = uint32_t(i);
    b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b[i].descriptorCount = 1;
    b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
  }
  VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  dli.bindingCount = kBindings;
  dli.pBindings = b;
  if (f.vkCreateDescriptorSetLayout(dev.device, &dli, nullptr, &dsl) != VK_SUCCESS) {
    error = "vkCreateDescriptorSetLayout failed";
    return false;
  }
  VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push)};
  VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pli.setLayoutCount = 1;
  pli.pSetLayouts = &dsl;
  pli.pushConstantRangeCount = 1;
  pli.pPushConstantRanges = &pcr;
  if (f.vkCreatePipelineLayout(dev.device, &pli, nullptr, &layout) != VK_SUCCESS) {
    error = "vkCreatePipelineLayout failed";
    return false;
  }
  for (int hbd = 0; hbd < 2; ++hbd) {
    for (int p = 0; p < kProgs; ++p) {
      const std::string path = dir + "/" + kProgNames[p] + (hbd ? "_hbd" : "_8") + ".spv";
      FILE *fp = fopen(path.c_str(), "rb");
      if (!fp) {
        error = "cannot open " + path;
        return false;
      }
      std::vector<uint32_t> code;
      uint32_t w;
      while (fread(&w, 4, 1, fp) == 1) code.push_back(w);
      fclose(fp);
      VkShaderModuleCreateInfo smi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
      smi.codeSize = code.size() * 4;
      smi.pCode = code.data();
      VkShaderModule mod;
      if (f.vkCreateShaderModule(dev.device, &smi, nullptr, &mod) != VK_SUCCESS) {
        error = "vkCreateShaderModule failed for " + path;
        return false;
      }
      VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
      cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
      cpi.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
      cpi.stage.module = mod;
      cpi.stage.pName = "main";
      cpi.layout = layout;
      const VkResult r =
          f.vkCreateComputePipelines(dev.device, VK_NULL_HANDLE, 1, &cpi, nullptr, &pipes[hbd][p]);
      f.vkDestroyShaderModule(dev.device, mod, nullptr);
      if (r != VK_SUCCESS) {
        error = "vkCreateComputePipelines failed for " + path;
        return false;
      }
    }
  }
  VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kBindings};
  VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  dpi.maxSets = 1;
  dpi.poolSizeCount = 1;
  dpi.pPoolSizes = &ps;
  if (f.vkCreateDescriptorPool(dev.device, &dpi, nullptr, &dpool) != VK_SUCCESS) {
    error = "vkCreateDescriptorPool failed";
    return false;
  }
  VkDescriptorSetAllocateInfo dai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  dai.descriptorPool = dpool;
  dai.descriptorSetCount = 1;
  dai.pSetLayouts = &dsl;
  if (f.vkAllocateDescriptorSets(dev.device, &dai, &dset) != VK_SUCCESS) {
    error = "vkAllocateDescriptorSets failed";
    return false;
  }
  return true;
}

bool Decoder::Impl::EnsureSlot(int idx, VP9_COMMON *cm, std::string &error) {
  Slot &s = slots[idx];
  const int aw = (cm->width + 7) & ~7, ah = (cm->height + 7) & ~7;
  const int sw = (cm->mi_cols + 7) / 8 * 64, sh = (cm->mi_rows + 7) / 8 * 64;
  const int bd = int(cm->bit_depth);
  const int bytes = bd > 8 ? 2 : 1;
  if (!(s.valid && s.width == cm->width && s.height == cm->height && s.bd == bd &&
        s.ss_x == cm->subsampling_x && s.ss_y == cm->subsampling_y)) {
    s.width = cm->width;
    s.height = cm->height;
    s.aw = aw;
    s.ah = ah;
    s.bd = bd;
    s.ss_x = cm->subsampling_x;
    s.ss_y = cm->subsampling_y;
    const int cw = sw >> s.ss_x, ch = sh >> s.ss_y;
    s.pg[0] = {0, sw, aw, ah};
    s.pg[1] = {sw * sh, cw, aw >> s.ss_x, ah >> s.ss_y};
    s.pg[2] = {sw * sh + cw * ch, cw, aw >> s.ss_x, ah >> s.ss_y};
    const VkDeviceSize need = VkDeviceSize(sw * sh + 2 * cw * ch) * bytes;
    if (s.buf.size < need) {
      f.vkDeviceWaitIdle(dev.device);
      Free(s.buf);
      if (!Alloc(s.buf, need, error)) return false;
    }
    s.valid = true;
  }
  return true;
}

void Decoder::Impl::HookTilesBegin(vp9_gpu_hooks *h, VP9Decoder *pbi) {
  Impl *self = Self(h);
  VP9_COMMON *cm = &pbi->common;
  FrameWork &fw = self->fw;
  fw.Reset((cm->mi_cols + 7) / 8, (cm->mi_rows + 7) / 8);
  fw.decoded = true;
  fw.slot = cm->new_fb_idx;
  fw.width = cm->width;
  fw.height = cm->height;
  fw.aligned_w = (cm->width + 7) & ~7;
  fw.aligned_h = (cm->height + 7) & ~7;
  fw.ss_x = cm->subsampling_x;
  fw.ss_y = cm->subsampling_y;
  fw.bd = int(cm->bit_depth);
  fw.intra_only = frame_is_intra_only(cm);
  for (int i = 0; i < 3; ++i) fw.ref_slot[i] = fw.intra_only ? -1 : cm->frame_refs[i].idx;
  std::string err;
  if (!self->EnsureSlot(fw.slot, cm, err) && self->hook_error.empty()) self->hook_error = err;
}

void Decoder::Impl::HookBlock(vp9_gpu_hooks *h, VP9Decoder *pbi, TileWorkerData *twd, int mi_row,
                              int mi_col, int bsize, int bwl, int bhl) {
  CaptureBlock(Self(h)->fw, pbi, twd, mi_row, mi_col, BLOCK_SIZE(bsize), bwl, bhl);
}

void Decoder::Impl::HookTilesEnd(vp9_gpu_hooks *h, VP9Decoder *pbi) {
  Impl *self = Self(h);
  std::string err;
  if (!CaptureFinish(self->fw, pbi, err) && self->hook_error.empty()) self->hook_error = err;
}

void Decoder::Impl::HookFrameDone(vp9_gpu_hooks *h, VP9Decoder *pbi) {
  Impl *self = Self(h);
  VP9_COMMON *cm = &pbi->common;
  const auto t0 = Clock::now();
  if (self->fw.decoded) {
    self->stats.parse_ms += Ms(self->parse_start, t0);
    std::string err;
    if (self->hook_error.empty() && !self->RunGpu(err)) self->hook_error = err;
    self->fw.decoded = false;
    ++self->stats.frames_decoded;
  }
  // libvpx outputs only the last frame of a packet (vp9_get_raw_frame after
  // the whole superframe); SVC packets carry several shown spatial layers.
  self->last_shown = cm->show_frame ? cm->new_fb_idx : -1;
  const auto t1 = Clock::now();
  self->gpu_side_ms += Ms(t0, t1);
  self->parse_start = t1;
}

void Decoder::Impl::Output(int idx) {
  const Slot &s = slots[idx];
  if (!s.valid) {
    if (hook_error.empty()) hook_error = "shown frame buffer was never decoded";
    return;
  }
  OutputFrame o{};
  o.width = s.width;
  o.height = s.height;
  o.bd = s.bd;
  o.ss_x = s.ss_x;
  o.ss_y = s.ss_y;
  const int bytes = s.bd > 8 ? 2 : 1;
  for (int p = 0; p < 3; ++p) {
    o.plane[p] = static_cast<const uint8_t *>(s.buf.map) + size_t(s.pg[p].off) * bytes;
    o.stride[p] = s.pg[p].stride;
  }
  ++stats.frames_shown;
  if (on_frame && *on_frame) (*on_frame)(o);
}

bool Decoder::Impl::RunGpu(std::string &error) {
  const auto t0 = Clock::now();
  FrameWork &w = fw;
  const Slot &cur = slots[w.slot];
  // Per-frame inputs.
  Params prm{};
  prm.bd = w.bd;
  prm.pix_max = (1 << w.bd) - 1;
  prm.ss_x = w.ss_x;
  prm.ss_y = w.ss_y;
  for (int p = 0; p < 3; ++p) prm.pl[p] = cur.pg[p];
  int ref_idx[3];
  for (int k = 0; k < 3; ++k) {
    ref_idx[k] = (w.ref_slot[k] >= 0 && slots[w.ref_slot[k]].valid) ? w.ref_slot[k] : w.slot;
    const Slot &r = slots[ref_idx[k]];
    for (int p = 0; p < 3; ++p) {
      prm.rpl[k * 3 + p] = r.pg[p];
      prm.rpl[k * 3 + p].w = p ? (r.width + r.ss_x) >> r.ss_x : r.width;
      prm.rpl[k * 3 + p].h = p ? (r.height + r.ss_y) >> r.ss_y : r.height;
    }
    if (!w.intra_only && ref_idx[k] != w.ref_slot[k]) {
      error = "reference frame buffer was never decoded";
      return false;
    }
  }
  memcpy(prm.lf_thr, w.lf_thr, sizeof(prm.lf_thr));
  for (int k = 0; k < 4; ++k)
    for (int ph = 0; ph < 16; ++ph)
      for (int t = 0; t < 8; ++t) prm.kernels[(k * 16 + ph) * 8 + t] = vp9_filter_kernels[k][ph][t];

  uint32_t tx_base[5] = {0};
  for (int t = 0; t < 4; ++t) tx_base[t + 1] = tx_base[t] + uint32_t(w.tx[t].size() / 4);
  struct Upload {
    int bind;
    const void *data;
    size_t bytes;
  };
  const Upload ups[] = {
      {kParams, &prm, sizeof(prm)},
      {kInterRecs, w.inter.data(), w.inter.size() * 4},
      {kTxRecs, nullptr, size_t(tx_base[4]) * 16},
      {kCoefs, w.coef.data(), w.coef.size() * 4},
      {kResid, nullptr, size_t(w.resid_words) * 4},
      {kIntraRecs, w.intra.data(), w.intra.size() * 4},
      {kChains, w.chains.data(), w.chains.size() * 4},
      {kLfCells, w.lf_cells.data(), w.lf_cells.size() * 4},
      {kStepList, w.lf_list.data(), w.lf_list.size() * 4},
  };
  for (const Upload &u : ups) {
    if (!Ensure(bufs[u.bind], u.bytes, error)) return false;
    if (u.data && u.bytes) memcpy(bufs[u.bind].map, u.data, u.bytes);
  }
  {
    uint8_t *dst = static_cast<uint8_t *>(bufs[kTxRecs].map);
    for (int t = 0; t < 4; ++t) {
      memcpy(dst + size_t(tx_base[t]) * 16, w.tx[t].data(), w.tx[t].size() * 4);
    }
  }
  VkDescriptorBufferInfo bi[kBindings];
  VkWriteDescriptorSet wr[kBindings];
  for (int i = 0; i < kBindings; ++i) {
    VkBuffer b;
    if (i == kCur) b = cur.buf.buf;
    else if (i <= kRef2) b = slots[ref_idx[i - kRef0]].buf.buf;
    else b = bufs[i].buf;
    bi[i] = {b, 0, VK_WHOLE_SIZE};
    wr[i] = VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    wr[i].dstSet = dset;
    wr[i].dstBinding = uint32_t(i);
    wr[i].descriptorCount = 1;
    wr[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    wr[i].pBufferInfo = &bi[i];
  }
  f.vkUpdateDescriptorSets(dev.device, kBindings, wr, 0, nullptr);

  // Commands.
  f.vkResetCommandBuffer(cmd, 0);
  VkCommandBufferBeginInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  f.vkBeginCommandBuffer(cmd, &cbi);
  if (timing) f.vkCmdResetQueryPool(cmd, qpool, 0, 8);
  auto ts = [&](uint32_t q) {
    if (timing) f.vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, qpool, q);
  };
  auto barrier = [&]() {
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    f.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0,
                           nullptr);
  };
  const int hbd = w.bd > 8;
  f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &dset, 0, nullptr);
  auto dispatch = [&](uint32_t groups, uint32_t base, uint32_t count, uint32_t arg0) {
    Push pc{base, count, arg0, 0};
    f.vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
    f.vkCmdDispatch(cmd, groups, 1, 1);
  };
  const uint32_t kMaxGroups = 65535;
  ts(0);
  const uint32_t ninter = uint32_t(w.inter.size() / 8);
  if (ninter) {
    f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipes[hbd][kInter]);
    for (uint32_t b = 0; b < ninter; b += kMaxGroups) {
      const uint32_t n = std::min(kMaxGroups, ninter - b);
      dispatch(n, b, n, 0);
    }
    barrier();
  }
  ts(1);
  for (int t = 0; t < 4; ++t) {
    const uint32_t n = tx_base[t + 1] - tx_base[t];
    if (!n) continue;
    const uint32_t per = 64u / (4u << t);  // blocks per workgroup
    f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipes[hbd][kTx4 + t]);
    for (uint32_t b = 0; b < n; b += kMaxGroups * per) {
      const uint32_t m = std::min(kMaxGroups * per, n - b);
      dispatch((m + per - 1) / per, tx_base[t] + b, m, 0);
    }
  }
  barrier();
  ts(2);
  if (!w.chains.empty()) {
    f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipes[hbd][kIntra]);
    for (size_t s = 0; s + 1 < w.chain_steps.size(); ++s) {
      const uint32_t n = w.chain_steps[s + 1] - w.chain_steps[s];
      if (!n) continue;
      dispatch(n, w.chain_steps[s], n, 0);
      barrier();
    }
  }
  ts(3);
  if (w.lf) {
    f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipes[hbd][kLf]);
    for (size_t s = 0; s + 1 < w.lf_steps.size(); ++s) {
      const uint32_t n = w.lf_steps[s + 1] - w.lf_steps[s];
      if (!n) continue;
      dispatch(n, w.lf_steps[s], n, uint32_t(w.sb_cols));
      barrier();
    }
  }
  ts(4);
  {
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    f.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                           0, 1, &mb, 0, nullptr, 0, nullptr);
  }
  f.vkEndCommandBuffer(cmd);
  VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  si.commandBufferCount = 1;
  si.pCommandBuffers = &cmd;
  f.vkResetFences(dev.device, 1, &fence);
  const auto t1 = Clock::now();
  if (f.vkQueueSubmit(dev.queue, 1, &si, fence) != VK_SUCCESS) {
    error = "vkQueueSubmit failed";
    return false;
  }
  if (f.vkWaitForFences(dev.device, 1, &fence, VK_TRUE, 60ull * 1000000000ull) != VK_SUCCESS) {
    error = "GPU timeout or device lost";
    return false;
  }
  const auto t2 = Clock::now();
  stats.record_ms += Ms(t0, t1);
  stats.wait_ms += Ms(t1, t2);
  if (timing) {
    uint64_t q[5];
    if (f.vkGetQueryPoolResults(dev.device, qpool, 0, 5, sizeof(q), q, 8,
                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS) {
      for (int i = 0; i < 4; ++i) stats.gpu_ms[i] += double(q[i + 1] - q[i]) * ts_period * 1e-6;
    }
  }
  return true;
}

Decoder::Decoder() : impl_(new Impl) {}
Decoder::~Decoder() = default;
const Stats &Decoder::stats() const { return impl_->stats; }

bool Decoder::Init(const DeviceInfo &dev, const std::string &shader_dir, bool timing,
                   std::string &error) {
  Impl &m = *impl_;
  m.dev = dev;
  m.timing = timing;
  auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(dev.gipa(dev.instance, "vkGetDeviceProcAddr"));
#define LOAD(n)                                                              \
  m.f.n = reinterpret_cast<PFN_##n>(gdpa(dev.device, #n));                   \
  if (!m.f.n) {                                                              \
    error = "missing Vulkan function " #n;                                   \
    return false;                                                            \
  }
  VP9GPU_DEVICE_FNS(LOAD)
#undef LOAD
  auto getMem = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
      dev.gipa(dev.instance, "vkGetPhysicalDeviceMemoryProperties"));
  auto getProps = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
      dev.gipa(dev.instance, "vkGetPhysicalDeviceProperties"));
  getMem(dev.phys, &m.memprops);
  VkPhysicalDeviceProperties props;
  getProps(dev.phys, &props);
  m.ts_period = props.limits.timestampPeriod;
  if (!m.LoadPipelines(shader_dir, error)) return false;
  VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  cpi.queueFamilyIndex = dev.family;
  if (m.f.vkCreateCommandPool(dev.device, &cpi, nullptr, &m.cpool) != VK_SUCCESS) {
    error = "vkCreateCommandPool failed";
    return false;
  }
  VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  cai.commandPool = m.cpool;
  cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cai.commandBufferCount = 1;
  m.f.vkAllocateCommandBuffers(dev.device, &cai, &m.cmd);
  VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  m.f.vkCreateFence(dev.device, &fci, nullptr, &m.fence);
  if (timing) {
    VkQueryPoolCreateInfo qpi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qpi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qpi.queryCount = 8;
    if (m.f.vkCreateQueryPool(dev.device, &qpi, nullptr, &m.qpool) != VK_SUCCESS) {
      error = "vkCreateQueryPool failed";
      return false;
    }
  }
  vpx_codec_dec_cfg_t cfg{};
  cfg.threads = 1;
  if (vpx_codec_dec_init(&m.codec, vpx_codec_vp9_dx(), &cfg, 0) != VPX_CODEC_OK) {
    error = "vpx_codec_dec_init failed";
    return false;
  }
  m.codec_open = true;
  m.hooks.user = &m;
  m.hooks.tiles_begin = &Impl::HookTilesBegin;
  m.hooks.block = &Impl::HookBlock;
  m.hooks.tiles_end = &Impl::HookTilesEnd;
  m.hooks.frame_done = &Impl::HookFrameDone;
  // libvpx's internal headers turn off the typed control wrappers.
  if (vpx_codec_control_(&m.codec, VP9D_SET_GPU_HOOKS, static_cast<void *>(&m.hooks)) !=
      VPX_CODEC_OK) {
    error = "VP9D_SET_GPU_HOOKS failed (libvpx not patched?)";
    return false;
  }
  return true;
}

bool Decoder::Decode(const uint8_t *data, size_t size,
                     const std::function<void(const OutputFrame &)> &on_frame,
                     std::string &error) {
  Impl &m = *impl_;
  m.on_frame = &on_frame;
  m.hook_error.clear();
  m.gpu_side_ms = 0;
  const auto t0 = Clock::now();
  m.parse_start = t0;
  m.last_shown = -1;
  const vpx_codec_err_t r = vpx_codec_decode(&m.codec, data, unsigned(size), nullptr, 0);
  vpx_codec_iter_t it = nullptr;
  while (vpx_codec_get_frame(&m.codec, &it) != nullptr) {
    if (m.last_shown < 0) {
      if (m.hook_error.empty()) m.hook_error = "libvpx output a frame the hooks did not see";
      break;
    }
    if (m.hook_error.empty()) m.Output(m.last_shown);
  }
  const auto t1 = Clock::now();
  m.stats.wall_ms += Ms(t0, t1);
  m.on_frame = nullptr;
  if (r != VPX_CODEC_OK) {
    const char *detail = vpx_codec_error_detail(&m.codec);
    error = std::string("libvpx: ") + vpx_codec_error(&m.codec) + (detail ? std::string(": ") + detail : "");
    return false;
  }
  if (!m.hook_error.empty()) {
    error = m.hook_error;
    return false;
  }
  return true;
}

}  // namespace vp9gpu

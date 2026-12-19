// vkbench: measured V3D compute throughput for the video-codec feasibility study.
// Prints one line per test: fp32 FMA GFLOP/s, int32 mul+add Gop/s, SSBO copy GB/s,
// bilinear texture fetches Gtexel/s, and the cost of an empty dispatch.
// Build on the Pi (no installs): see build.sh. Run with the kit's ICD:
//   VK_DRIVER_FILES=kit/icd.json ./vkbench SPV_DIR
#include <vulkan/vulkan.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#define CHECK(x)                                                         \
   do {                                                                  \
      VkResult r_ = (x);                                                 \
      if (r_ != VK_SUCCESS) {                                            \
         std::fprintf(stderr, "%s failed: %d (line %d)\n", #x, r_, __LINE__); \
         std::exit(1);                                                   \
      }                                                                  \
   } while (0)

struct Ctx {
   VkInstance inst;
   VkPhysicalDevice pd;
   VkDevice dev;
   VkQueue q;
   uint32_t qf;
   VkCommandPool pool;
   VkPhysicalDeviceMemoryProperties mem;
};

static uint32_t
mem_type(const Ctx &c, uint32_t bits, VkMemoryPropertyFlags want)
{
   for (uint32_t i = 0; i < c.mem.memoryTypeCount; i++)
      if ((bits & (1u << i)) && (c.mem.memoryTypes[i].propertyFlags & want) == want)
         return i;
   std::fprintf(stderr, "no memory type\n");
   std::exit(1);
}

struct Buf {
   VkBuffer b;
   VkDeviceMemory m;
};

static Buf
make_buf(const Ctx &c, VkDeviceSize size)
{
   Buf r;
   VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
   bi.size = size;
   bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
   CHECK(vkCreateBuffer(c.dev, &bi, nullptr, &r.b));
   VkMemoryRequirements mr;
   vkGetBufferMemoryRequirements(c.dev, r.b, &mr);
   VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
   ai.allocationSize = mr.size;
   ai.memoryTypeIndex = mem_type(c, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   CHECK(vkAllocateMemory(c.dev, &ai, nullptr, &r.m));
   CHECK(vkBindBufferMemory(c.dev, r.b, r.m, 0));
   return r;
}

static VkShaderModule
load_spv(const Ctx &c, const std::string &path)
{
   std::ifstream f(path, std::ios::binary);
   std::vector<char> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
   if (d.empty()) {
      std::fprintf(stderr, "cannot read %s\n", path.c_str());
      std::exit(1);
   }
   VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
   ci.codeSize = d.size();
   ci.pCode = reinterpret_cast<const uint32_t *>(d.data());
   VkShaderModule m;
   CHECK(vkCreateShaderModule(c.dev, &ci, nullptr, &m));
   return m;
}

struct Pipe {
   VkDescriptorSetLayout dsl;
   VkPipelineLayout pl;
   VkPipeline p;
   VkDescriptorPool dp;
   VkDescriptorSet ds;
};

// bindings 0, 1: storage buffers; 2: combined image sampler (optional).
static Pipe
make_pipe(const Ctx &c, VkShaderModule sm, VkBuffer b0, VkBuffer b1, VkImageView iv,
          VkSampler smp)
{
   Pipe r;
   VkDescriptorSetLayoutBinding bd[3] = {};
   for (uint32_t i = 0; i < 2; i++) {
      bd[i].binding = i;
      bd[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      bd[i].descriptorCount = 1;
      bd[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
   }
   bd[2].binding = 2;
   bd[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   bd[2].descriptorCount = 1;
   bd[2].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
   VkDescriptorSetLayoutCreateInfo dli = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
   dli.bindingCount = 3;
   dli.pBindings = bd;
   CHECK(vkCreateDescriptorSetLayout(c.dev, &dli, nullptr, &r.dsl));
   VkPushConstantRange pc = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 12};
   VkPipelineLayoutCreateInfo pli = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
   pli.setLayoutCount = 1;
   pli.pSetLayouts = &r.dsl;
   pli.pushConstantRangeCount = 1;
   pli.pPushConstantRanges = &pc;
   CHECK(vkCreatePipelineLayout(c.dev, &pli, nullptr, &r.pl));
   VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
   ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
   ci.stage.module = sm;
   ci.stage.pName = "main";
   ci.layout = r.pl;
   CHECK(vkCreateComputePipelines(c.dev, VK_NULL_HANDLE, 1, &ci, nullptr, &r.p));
   VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2},
                                 {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}};
   VkDescriptorPoolCreateInfo dpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
   dpi.maxSets = 1;
   dpi.poolSizeCount = 2;
   dpi.pPoolSizes = ps;
   CHECK(vkCreateDescriptorPool(c.dev, &dpi, nullptr, &r.dp));
   VkDescriptorSetAllocateInfo dai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
   dai.descriptorPool = r.dp;
   dai.descriptorSetCount = 1;
   dai.pSetLayouts = &r.dsl;
   CHECK(vkAllocateDescriptorSets(c.dev, &dai, &r.ds));
   VkDescriptorBufferInfo bi[2] = {{b0, 0, VK_WHOLE_SIZE}, {b1, 0, VK_WHOLE_SIZE}};
   VkDescriptorImageInfo ii = {smp, iv, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
   VkWriteDescriptorSet w[3] = {};
   for (uint32_t i = 0; i < 3; i++) {
      w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      w[i].dstSet = r.ds;
      w[i].dstBinding = i;
      w[i].descriptorCount = 1;
   }
   w[0].descriptorType = w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   w[0].pBufferInfo = &bi[0];
   w[1].pBufferInfo = &bi[1];
   w[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   w[2].pImageInfo = &ii;
   vkUpdateDescriptorSets(c.dev, iv ? 3 : 2, w, 0, nullptr);
   return r;
}

// Records `reps` dispatches of `groups` workgroups and returns seconds for the
// whole submission (median of 3).
static double
run(const Ctx &c, const Pipe &p, uint32_t groups, uint32_t reps, const uint32_t pc[3],
    bool barrier, uint32_t groups_y = 1)
{
   VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
   ai.commandPool = c.pool;
   ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   ai.commandBufferCount = 1;
   VkCommandBuffer cb;
   CHECK(vkAllocateCommandBuffers(c.dev, &ai, &cb));
   VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   CHECK(vkBeginCommandBuffer(cb, &bi));
   vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p.p);
   vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p.pl, 0, 1, &p.ds, 0, nullptr);
   vkCmdPushConstants(cb, p.pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 12, pc);
   VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
   mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
   mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
   for (uint32_t i = 0; i < reps; i++) {
      vkCmdDispatch(cb, groups, groups_y, 1);
      if (barrier)
         vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                              VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0,
                              nullptr, 0, nullptr);
   }
   CHECK(vkEndCommandBuffer(cb));
   VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VkFence f;
   CHECK(vkCreateFence(c.dev, &fi, nullptr, &f));
   double t[3];
   for (int k = 0; k < 4; k++) {
      VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
      si.commandBufferCount = 1;
      si.pCommandBuffers = &cb;
      auto t0 = std::chrono::steady_clock::now();
      CHECK(vkQueueSubmit(c.q, 1, &si, f));
      CHECK(vkWaitForFences(c.dev, 1, &f, VK_TRUE, UINT64_MAX));
      auto t1 = std::chrono::steady_clock::now();
      CHECK(vkResetFences(c.dev, 1, &f));
      if (k > 0) /* first run warms up caches and clocks */
         t[k - 1] = std::chrono::duration<double>(t1 - t0).count();
   }
   vkDestroyFence(c.dev, f, nullptr);
   vkFreeCommandBuffers(c.dev, c.pool, 1, &cb);
   if (t[0] > t[1]) std::swap(t[0], t[1]);
   if (t[1] > t[2]) std::swap(t[1], t[2]);
   if (t[0] > t[1]) std::swap(t[0], t[1]);
   return t[1];
}

int
main(int argc, char **argv)
{
   std::string dir = argc > 1 ? argv[1] : ".";
   Ctx c = {};
   VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
   app.apiVersion = VK_API_VERSION_1_1;
   VkInstanceCreateInfo ii = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
   ii.pApplicationInfo = &app;
   CHECK(vkCreateInstance(&ii, nullptr, &c.inst));
   uint32_t n = 1;
   VkResult er = vkEnumeratePhysicalDevices(c.inst, &n, &c.pd);
   if ((er != VK_SUCCESS && er != VK_INCOMPLETE) || n == 0) {
      std::fprintf(stderr, "no device\n");
      return 1;
   }
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(c.pd, &props);
   vkGetPhysicalDeviceMemoryProperties(c.pd, &c.mem);
   uint32_t nq = 0;
   vkGetPhysicalDeviceQueueFamilyProperties(c.pd, &nq, nullptr);
   std::vector<VkQueueFamilyProperties> qp(nq);
   vkGetPhysicalDeviceQueueFamilyProperties(c.pd, &nq, qp.data());
   for (c.qf = 0; c.qf < nq && !(qp[c.qf].queueFlags & VK_QUEUE_COMPUTE_BIT); c.qf++) {}
   float prio = 1.0f;
   VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
   qi.queueFamilyIndex = c.qf;
   qi.queueCount = 1;
   qi.pQueuePriorities = &prio;
   VkDeviceCreateInfo di = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
   di.queueCreateInfoCount = 1;
   di.pQueueCreateInfos = &qi;
   CHECK(vkCreateDevice(c.pd, &di, nullptr, &c.dev));
   vkGetDeviceQueue(c.dev, c.qf, 0, &c.q);
   VkCommandPoolCreateInfo pci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   pci.queueFamilyIndex = c.qf;
   CHECK(vkCreateCommandPool(c.dev, &pci, nullptr, &c.pool));
   std::printf("VKBENCH device=%s\n", props.deviceName);

   const uint32_t inv = 64 * 1024; /* invocations for the ALU tests */
   Buf out = make_buf(c, 64ull << 20), src = make_buf(c, 64ull << 20);

   /* R8 2048x2048 sampled image for the TMU test. */
   VkImageCreateInfo ici = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
   ici.imageType = VK_IMAGE_TYPE_2D;
   ici.format = VK_FORMAT_R8_UNORM;
   ici.extent = {2048, 2048, 1};
   ici.mipLevels = ici.arrayLayers = 1;
   ici.samples = VK_SAMPLE_COUNT_1_BIT;
   ici.tiling = VK_IMAGE_TILING_OPTIMAL;
   ici.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
   VkImage img;
   CHECK(vkCreateImage(c.dev, &ici, nullptr, &img));
   VkMemoryRequirements mr;
   vkGetImageMemoryRequirements(c.dev, img, &mr);
   VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
   mai.allocationSize = mr.size;
   mai.memoryTypeIndex = mem_type(c, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   VkDeviceMemory imem;
   CHECK(vkAllocateMemory(c.dev, &mai, nullptr, &imem));
   CHECK(vkBindImageMemory(c.dev, img, imem, 0));
   VkImageViewCreateInfo vci = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
   vci.image = img;
   vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
   vci.format = VK_FORMAT_R8_UNORM;
   vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
   VkImageView iv;
   CHECK(vkCreateImageView(c.dev, &vci, nullptr, &iv));
   VkSamplerCreateInfo sci = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
   sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
   sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
   VkSampler smp;
   CHECK(vkCreateSampler(c.dev, &sci, nullptr, &smp));
   {
      /* UNDEFINED -> SHADER_READ_ONLY (contents do not matter). */
      VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
      ai.commandPool = c.pool;
      ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      ai.commandBufferCount = 1;
      VkCommandBuffer cb;
      CHECK(vkAllocateCommandBuffers(c.dev, &ai, &cb));
      VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
      CHECK(vkBeginCommandBuffer(cb, &bi));
      VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
      b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
      b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
      b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      b.image = img;
      b.subresourceRange = vci.subresourceRange;
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                           VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0,
                           nullptr, 1, &b);
      CHECK(vkEndCommandBuffer(cb));
      VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
      si.commandBufferCount = 1;
      si.pCommandBuffers = &cb;
      CHECK(vkQueueSubmit(c.q, 1, &si, VK_NULL_HANDLE));
      CHECK(vkQueueWaitIdle(c.q));
   }

   {
      Pipe p = make_pipe(c, load_spv(c, dir + "/fma.spv"), out.b, src.b, VK_NULL_HANDLE,
                         VK_NULL_HANDLE);
      float a = 0.999f, b = 0.001f;
      uint32_t pc[3] = {4096};
      std::memcpy(&pc[1], &a, 4);
      std::memcpy(&pc[2], &b, 4);
      double t = run(c, p, inv / 64, 1, pc, false);
      std::printf("VKBENCH fp32_fma gflops=%.2f (%.3f s)\n",
                  double(inv) * 4096 * 8 * 4 * 2 / t / 1e9, t);
      pc[0] = 1024;
      t = run(c, p, 4 * inv / 64, 1, pc, false);
      std::printf("VKBENCH fp32_fma_256k gflops=%.2f (%.3f s)\n",
                  4.0 * inv * 1024 * 8 * 4 * 2 / t / 1e9, t);
   }
   {
      Pipe p = make_pipe(c, load_spv(c, dir + "/imad.spv"), out.b, src.b, VK_NULL_HANDLE,
                         VK_NULL_HANDLE);
      uint32_t pc[3] = {4096, 3, 7};
      double t = run(c, p, inv / 64, 1, pc, false);
      std::printf("VKBENCH int32_muladd gops=%.2f (%.3f s)\n",
                  double(inv) * 4096 * 8 * 4 * 2 / t / 1e9, t);
   }
   {
      Pipe p = make_pipe(c, load_spv(c, dir + "/copy.spv"), out.b, src.b, VK_NULL_HANDLE,
                         VK_NULL_HANDLE);
      uint32_t pc[3] = {1, 1, 0};
      /* 32 MiB per dispatch: 32768 groups of 64 (maxComputeWorkGroupCount[0] is 65535). */
      const uint32_t bytes = 32u << 20, n16 = bytes / 16;
      double t = run(c, p, n16 / 64, 8, pc, false);
      std::printf("VKBENCH ssbo_copy gbps=%.2f (read+write, %.3f s for 8 x 32 MiB)\n",
                  8.0 * 2 * bytes / t / 1e9, t);
   }
   {
      Pipe p = make_pipe(c, load_spv(c, dir + "/tmu.spv"), out.b, src.b, iv, smp);
      float sx = 0.5f / 2048, sy = 0.25f / 2048;
      uint32_t pc[3] = {64};
      std::memcpy(&pc[1], &sx, 4);
      std::memcpy(&pc[2], &sy, 4);
      const uint32_t tinv = 256 * 1024;
      double t = run(c, p, tinv / 64, 1, pc, false);
      std::printf("VKBENCH tmu_bilinear gtexels=%.3f (%.3f s)\n",
                  double(tinv) * 64 * 8 / t / 1e9, t);
   }
   {
      Pipe p = make_pipe(c, load_spv(c, dir + "/copy.spv"), out.b, src.b, VK_NULL_HANDLE,
                         VK_NULL_HANDLE);
      uint32_t pc[3] = {1, 1, 0};
      double t = run(c, p, 1, 1000, pc, true);
      std::printf("VKBENCH dispatch_with_barrier us=%.1f (1000 one-group dispatches)\n",
                  t / 1000 * 1e6);
   }
   {
      /* 8-tap separable MC, 8-bit luma, 16x16 blocks, frame in the 64 MiB buffers. */
      Pipe p = make_pipe(c, load_spv(c, dir + "/mc8.spv"), out.b, src.b, VK_NULL_HANDLE,
                         VK_NULL_HANDLE);
      const uint32_t dims[2][2] = {{1920, 1088}, {3840, 2160}};
      for (auto &d : dims) {
         uint32_t pc[3] = {d[0], d[1], 0};
         double t = run(c, p, d[0] / 16, 10, pc, false, (d[1] + 15) / 16);
         double mpix = 10.0 * d[0] * d[1] / t / 1e6;
         std::printf("VKBENCH mc8tap_2d_%ux%u mpix=%.1f (one 8-bit plane per pass; frames/s at "
                     "4:2:0 with chroma as half the luma cost: %.1f)\n",
                     d[0], d[1], mpix, mpix / (1.5 * d[0] * d[1] / 1e6));
      }
   }
   vkDeviceWaitIdle(c.dev);
   return 0;
}

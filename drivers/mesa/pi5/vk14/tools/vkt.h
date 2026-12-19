/* vkt.h: tiny Vulkan test harness that loads one ICD directly (no loader).
 * Used by the vk14 lane's feature tests. Under the V3D no-device shim the
 * submissions do nothing, so tests there only prove recording and pipeline
 * compilation; on the Pi they check real pixels/values (VKT_GPU=1).
 */
#ifndef VKT_H
#define VKT_H
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VKF(x) \
   X(vkCreateInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) \
   X(vkGetPhysicalDeviceFeatures2) X(vkGetPhysicalDeviceMemoryProperties) X(vkCreateDevice) \
   X(vkGetDeviceQueue) X(vkCreateBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) \
   X(vkBindBufferMemory) X(vkMapMemory) X(vkCreateShaderModule) X(vkCreateDescriptorSetLayout) \
   X(vkCreatePipelineLayout) X(vkCreateComputePipelines) X(vkCreateGraphicsPipelines) \
   X(vkCreateDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) \
   X(vkCreateCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) \
   X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdDispatch) X(vkCmdPushConstants) \
   X(vkQueueSubmit) X(vkQueueWaitIdle) X(vkCreateImage) X(vkGetImageMemoryRequirements) \
   X(vkBindImageMemory) X(vkCreateImageView) X(vkCmdBeginRendering) X(vkCmdEndRendering) \
   X(vkCmdPipelineBarrier) X(vkCmdCopyImageToBuffer) X(vkCmdDraw) X(vkCmdDrawIndexed) X(vkCmdFillBuffer) X(vkCmdExecuteCommands) \
   X(vkCmdDrawIndirect) X(vkCmdDrawIndexedIndirect) X(vkCmdBindIndexBuffer) X(vkCmdBindVertexBuffers) \
   X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdClearColorImage) X(vkCreateSampler) \
   X(vkCmdDrawIndirectCount) X(vkCmdDrawIndexedIndirectCount) X(vkCmdCopyBuffer) \
   X(vkGetPhysicalDeviceFormatProperties) X(vkDeviceWaitIdle) X(vkGetPhysicalDeviceProperties2) \
   X(vkFreeMemory) X(vkCmdBindVertexBuffers2) X(vkCmdCopyBufferToImage) X(vkGetPhysicalDeviceImageFormatProperties) \
   X(vkCreateQueryPool) X(vkGetQueryPoolResults) X(vkGetPhysicalDeviceQueueFamilyProperties2) X(vkDestroyDevice) \
   X(vkGetBufferDeviceAddress) X(vkCmdCopyMemoryIndirectKHR) X(vkCmdPipelineBarrier2) \
   X(vkCreateBufferView) X(vkGetDescriptorSetLayoutSupport) X(vkCmdCopyImage) \
   X(vkDestroyPipeline) X(vkGetPipelineKeyKHR) X(vkCreatePipelineBinariesKHR) X(vkGetPipelineBinaryDataKHR) \
   X(vkDestroyPipelineBinaryKHR) X(vkReleaseCapturedPipelineDataKHR) \
   X(vkGetPhysicalDeviceFeatures) X(vkCmdResetQueryPool) X(vkCmdBeginQuery) X(vkCmdEndQuery) \
   X(vkCmdCopyQueryPoolResults)

struct vkt {
   void *lib;
   PFN_vkGetInstanceProcAddr gipa;
   VkInstance inst;
   VkPhysicalDevice pd;
   VkPhysicalDeviceProperties props;
   VkPhysicalDeviceMemoryProperties mem;
   VkDevice dev;
   VkQueue q;
   VkCommandPool pool;
   int gpu; /* 1: real GPU, results are checked */
   const char *spv_dir;
#define X(n) PFN_##n n;
   VKF(X)
#undef X
   PFN_vkCmdDrawMultiEXT vkCmdDrawMultiEXT;
   PFN_vkCmdDrawMultiIndexedEXT vkCmdDrawMultiIndexedEXT;
};

static int vkt_fail;
static VKAPI_ATTR VkBool32 VKAPI_CALL vkt_debug_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT type,
                                                   const VkDebugUtilsMessengerCallbackDataEXT *d, void *u)
{
   (void)type; (void)u;
   if (sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
      fprintf(stderr, "DRIVER: %s\n", d->pMessage);
   return VK_FALSE;
}
#define VKT_CHECK(c, ...) do { if (!(c)) { vkt_fail++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define VKR(x) do { VkResult _r = (x); if (_r) { printf("VKERR %d at %s:%d: %s\n", _r, __FILE__, __LINE__, #x); exit(3); } } while (0)

/* Crash report: the faulting PC and return address, the mappings that
 * hold them (offset = addr - start + file offset; addr2line -f -e LIB OFF)
 * and a backtrace.
 */
#include <execinfo.h>
#include <signal.h>
#include <ucontext.h>
static void vkt_where(const char *what, unsigned long a)
{
   dprintf(2, "CRASH %s 0x%lx\n", what, a);
   FILE *m = fopen("/proc/self/maps", "r");
   char line[512];
   while (m && fgets(line, sizeof(line), m)) {
      unsigned long lo, hi;
      if (sscanf(line, "%lx-%lx", &lo, &hi) == 2 && a >= lo && a < hi)
         dprintf(2, "CRASH %s in %s", what, line);
   }
   if (m)
      fclose(m);
}
static void vkt_crash(int sig, siginfo_t *si, void *ctx)
{
   dprintf(2, "CRASH signal %d addr %p\n", sig, si->si_addr);
#if defined(__aarch64__) && defined(__linux__)
   ucontext_t *uc = ctx;
   vkt_where("pc", (unsigned long)uc->uc_mcontext.pc);
   vkt_where("lr", (unsigned long)uc->uc_mcontext.regs[30]);
#else
   (void)ctx;
#endif
   void *f[48];
   int n = backtrace(f, 48);
   backtrace_symbols_fd(f, n, 2);
   _Exit(128 + sig);
}
static void vkt_crash_handlers(void)
{
   struct sigaction sa;
   memset(&sa, 0, sizeof(sa));
   sa.sa_sigaction = vkt_crash;
   sa.sa_flags = SA_SIGINFO;
   sigaction(SIGSEGV, &sa, NULL);
   sigaction(SIGBUS, &sa, NULL);
   sigaction(SIGABRT, &sa, NULL);
}

/* argv: icd [spv_dir]. features2 may chain extra feature structs to enable. */
static void vkt_init(struct vkt *t, int argc, char **argv, void *features2_pnext,
                     const char **exts, uint32_t next)
{
   memset(t, 0, sizeof(*t));
   vkt_crash_handlers();
   t->spv_dir = argc > 2 ? argv[2] : ".";
   t->gpu = getenv("VKT_GPU") && atoi(getenv("VKT_GPU"));
   t->lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
   if (!t->lib) { printf("dlopen %s\n", dlerror()); exit(2); }
   VkResult (*neg)(uint32_t *) = (VkResult (*)(uint32_t *))dlsym(t->lib, "vk_icdNegotiateLoaderICDInterfaceVersion");
   uint32_t iv = 5; if (neg) neg(&iv);
   t->gipa = (PFN_vkGetInstanceProcAddr)dlsym(t->lib, "vk_icdGetInstanceProcAddr");
   t->vkCreateInstance = (PFN_vkCreateInstance)t->gipa(NULL, "vkCreateInstance");
   VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_4 };
   /* messenger chained at instance creation: driver errors (e.g. SPIR-V
    * parse failures in release builds) are printed to stderr */
   VkDebugUtilsMessengerCreateInfoEXT dm = { .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
      .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
      .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT,
      .pfnUserCallback = vkt_debug_cb };
   const char *iext[] = { "VK_EXT_debug_utils" };
   VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pNext = &dm, .pApplicationInfo = &app,
                                .enabledExtensionCount = 1, .ppEnabledExtensionNames = iext };
   VKR(t->vkCreateInstance(&ici, NULL, &t->inst));
#define X(n) t->n = (PFN_##n)t->gipa(t->inst, #n);
   VKF(X)
#undef X
   t->vkCmdDrawMultiEXT = (PFN_vkCmdDrawMultiEXT)t->gipa(t->inst, "vkCmdDrawMultiEXT");
   t->vkCmdDrawMultiIndexedEXT = (PFN_vkCmdDrawMultiIndexedEXT)t->gipa(t->inst, "vkCmdDrawMultiIndexedEXT");
   uint32_t n = 1; t->vkEnumeratePhysicalDevices(t->inst, &n, &t->pd);
   if (!n) { printf("no device\n"); exit(2); }
   t->vkGetPhysicalDeviceProperties(t->pd, &t->props);
   t->vkGetPhysicalDeviceMemoryProperties(t->pd, &t->mem);
   /* enable every core feature the device reports, plus the caller's chain */
   VkPhysicalDeviceVulkan14Features f14 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES, .pNext = features2_pnext };
   VkPhysicalDeviceVulkan13Features f13 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .pNext = &f14 };
   VkPhysicalDeviceVulkan12Features f12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .pNext = &f13 };
   VkPhysicalDeviceVulkan11Features f11 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, .pNext = &f12 };
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f11 };
   t->vkGetPhysicalDeviceFeatures2(t->pd, &f2);
   /* VKT_NO_ROBUST=1: compile as an application that leaves robustness off (FFmpeg, most games) */
   if (getenv("VKT_NO_ROBUST")) { f2.features.robustBufferAccess = VK_FALSE; f13.robustImageAccess = VK_FALSE; }
   float prio = 1;
   VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &prio };
   VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f2, .queueCreateInfoCount = 1,
                              .pQueueCreateInfos = &qci, .enabledExtensionCount = next, .ppEnabledExtensionNames = exts };
   VKR(t->vkCreateDevice(t->pd, &dci, NULL, &t->dev));
   t->vkGetDeviceQueue(t->dev, 0, 0, &t->q);
   VkCommandPoolCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT };
   VKR(t->vkCreateCommandPool(t->dev, &pci, NULL, &t->pool));
}

static uint32_t vkt_memtype(struct vkt *t, uint32_t bits, VkMemoryPropertyFlags want)
{
   for (uint32_t i = 0; i < t->mem.memoryTypeCount; i++)
      if ((bits & (1u << i)) && (t->mem.memoryTypes[i].propertyFlags & want) == want) return i;
   printf("no memory type\n"); exit(3);
}

struct vkt_buf { VkBuffer b; VkDeviceMemory m; void *map; VkDeviceSize size; };
static struct vkt_buf vkt_buffer_ex(struct vkt *t, VkDeviceSize size, VkBufferUsageFlags usage, const void *alloc_pnext);
static struct vkt_buf vkt_buffer(struct vkt *t, VkDeviceSize size, VkBufferUsageFlags usage)
{
   return vkt_buffer_ex(t, size, usage, NULL);
}
/* Buffer with a device address (VkBuffer usage + allocation flag) */
static uint64_t vkt_bda(struct vkt *t, struct vkt_buf *b)
{
   VkBufferDeviceAddressInfo i = { .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = b->b };
   return t->vkGetBufferDeviceAddress(t->dev, &i);
}
static struct vkt_buf vkt_buffer_bda(struct vkt *t, VkDeviceSize size, VkBufferUsageFlags usage)
{
   static const VkMemoryAllocateFlagsInfo fl = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
                                                 .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT };
   return vkt_buffer_ex(t, size, usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, &fl);
}
static struct vkt_buf vkt_buffer_ex(struct vkt *t, VkDeviceSize size, VkBufferUsageFlags usage, const void *alloc_pnext)
{
   struct vkt_buf r = { .size = size };
   VkBufferCreateInfo bci = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = usage };
   VKR(t->vkCreateBuffer(t->dev, &bci, NULL, &r.b));
   VkMemoryRequirements mr; t->vkGetBufferMemoryRequirements(t->dev, r.b, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = alloc_pnext, .allocationSize = mr.size,
      .memoryTypeIndex = vkt_memtype(t, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) };
   VKR(t->vkAllocateMemory(t->dev, &mai, NULL, &r.m));
   VKR(t->vkBindBufferMemory(t->dev, r.b, r.m, 0));
   VKR(t->vkMapMemory(t->dev, r.m, 0, VK_WHOLE_SIZE, 0, &r.map));
   memset(r.map, 0, size);
   return r;
}

static VkShaderModule vkt_shader(struct vkt *t, const char *name)
{
   char path[512]; snprintf(path, sizeof(path), "%s/%s.spv", t->spv_dir, name);
   FILE *f = fopen(path, "rb"); if (!f) { printf("missing %s\n", path); exit(2); }
   fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
   uint32_t *code = malloc(n); if (fread(code, 1, n, f) != (size_t)n) exit(2); fclose(f);
   VkShaderModuleCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n, .pCode = code };
   VkShaderModule m; VKR(t->vkCreateShaderModule(t->dev, &ci, NULL, &m)); free(code);
   return m;
}

static VkCommandBuffer vkt_begin(struct vkt *t)
{
   VkCommandBufferAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = t->pool,
                                      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
   VkCommandBuffer cb; VKR(t->vkAllocateCommandBuffers(t->dev, &ai, &cb));
   VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
   VKR(t->vkBeginCommandBuffer(cb, &bi));
   return cb;
}

static void vkt_submit(struct vkt *t, VkCommandBuffer cb)
{
   VKR(t->vkEndCommandBuffer(cb));
   VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };
   VKR(t->vkQueueSubmit(t->q, 1, &si, VK_NULL_HANDLE));
   VKR(t->vkQueueWaitIdle(t->q));
}

/* Compute pipeline with nbuf storage buffers at set 0 bindings 0..nbuf-1 and
 * an optional 128-byte push constant range. */
struct vkt_compute { VkPipeline p; VkPipelineLayout l; VkDescriptorSet s; };
static struct vkt_compute vkt_compute_types(struct vkt *t, const char *spv, struct vkt_buf *bufs, uint32_t nbuf,
                                            const VkDescriptorType *types);
static struct vkt_compute vkt_compute(struct vkt *t, const char *spv, struct vkt_buf *bufs, uint32_t nbuf)
{
   return vkt_compute_types(t, spv, bufs, nbuf, NULL);
}

/* As vkt_compute, with a descriptor type per binding (NULL: all storage buffers). */
static struct vkt_compute vkt_compute_types(struct vkt *t, const char *spv, struct vkt_buf *bufs, uint32_t nbuf,
                                            const VkDescriptorType *types)
{
   struct vkt_compute c;
   VkDescriptorSetLayoutBinding b[16];
   for (uint32_t i = 0; i < nbuf; i++)
      b[i] = (VkDescriptorSetLayoutBinding){ .binding = i, .descriptorType = types ? types[i] : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                             .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_ALL };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = nbuf, .pBindings = b };
   VkDescriptorSetLayout dsl; VKR(t->vkCreateDescriptorSetLayout(t->dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_ALL, .size = 128 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VKR(t->vkCreatePipelineLayout(t->dev, &plci, NULL, &c.l));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = c.l,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(t, spv), .pName = "main" } };
   VKR(t->vkCreateComputePipelines(t->dev, VK_NULL_HANDLE, 1, &cci, NULL, &c.p));
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16 }, { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 16 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t->vkCreateDescriptorPool(t->dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VKR(t->vkAllocateDescriptorSets(t->dev, &dsai, &c.s));
   for (uint32_t i = 0; i < nbuf; i++) {
      VkDescriptorBufferInfo bi = { bufs[i].b, 0, VK_WHOLE_SIZE };
      VkWriteDescriptorSet w = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = c.s, .dstBinding = i, .descriptorCount = 1,
                                 .descriptorType = b[i].descriptorType, .pBufferInfo = &bi };
      t->vkUpdateDescriptorSets(t->dev, 1, &w, 0, NULL);
   }
   return c;
}

static void vkt_dispatch(struct vkt *t, struct vkt_compute *c, uint32_t x, const void *push, uint32_t push_size)
{
   VkCommandBuffer cb = vkt_begin(t);
   t->vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, c->p);
   t->vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, c->l, 0, 1, &c->s, 0, NULL);
   if (push_size) t->vkCmdPushConstants(cb, c->l, VK_SHADER_STAGE_ALL, 0, push_size, push);
   t->vkCmdDispatch(cb, x, 1, 1);
   vkt_submit(t, cb);
}

/* Colour target + readback buffer for graphics tests. */
struct vkt_target { VkImage img; VkImageView view; VkDeviceMemory mem; struct vkt_buf rb; uint32_t w, h; VkFormat fmt; uint32_t bpp; };
static struct vkt_target vkt_target(struct vkt *t, uint32_t w, uint32_t h, VkFormat fmt, uint32_t bpp)
{
   struct vkt_target r = { .w = w, .h = h, .fmt = fmt, .bpp = bpp };
   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmt,
      .extent = { w, h, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
   VKR(t->vkCreateImage(t->dev, &ici, NULL, &r.img));
   VkMemoryRequirements mr; t->vkGetImageMemoryRequirements(t->dev, r.img, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
                                .memoryTypeIndex = vkt_memtype(t, mr.memoryTypeBits, 0) };
   VKR(t->vkAllocateMemory(t->dev, &mai, NULL, &r.mem));
   VKR(t->vkBindImageMemory(t->dev, r.img, r.mem, 0));
   VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = r.img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = fmt, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
   VKR(t->vkCreateImageView(t->dev, &vci, NULL, &r.view));
   r.rb = vkt_buffer(t, (VkDeviceSize)w * h * bpp, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   return r;
}

static void vkt_begin_render(struct vkt *t, VkCommandBuffer cb, struct vkt_target *tg, const VkClearColorValue *clear)
{
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .image = tg->img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   VkRenderingAttachmentInfo ca = { .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = tg->view,
      .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .clearValue = { .color = *clear } };
   VkRenderingInfo ri = { .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = { { 0, 0 }, { tg->w, tg->h } }, .layerCount = 1,
                          .colorAttachmentCount = 1, .pColorAttachments = &ca };
   t->vkCmdBeginRendering(cb, &ri);
   VkViewport vp = { 0, 0, (float)tg->w, (float)tg->h, 0, 1 };
   VkRect2D sc = { { 0, 0 }, { tg->w, tg->h } };
   t->vkCmdSetViewport(cb, 0, 1, &vp);
   t->vkCmdSetScissor(cb, 0, 1, &sc);
}

static void vkt_end_render(struct vkt *t, VkCommandBuffer cb, struct vkt_target *tg)
{
   t->vkCmdEndRendering(cb);
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT, .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, .image = tg->img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   VkBufferImageCopy r = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { tg->w, tg->h, 1 } };
   t->vkCmdCopyImageToBuffer(cb, tg->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, tg->rb.b, 1, &r);
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
}

/* Graphics pipeline: vertex + fragment SPIR-V, no vertex inputs, given topology,
 * one colour attachment of fmt, dynamic viewport/scissor, empty layout plus
 * optional descriptor set layout. */
static VkPipeline vkt_graphics(struct vkt *t, const char *vs, const char *fs, VkPrimitiveTopology topo, VkFormat fmt,
                               VkPipelineLayout layout)
{
   VkPipelineShaderStageCreateInfo st[2] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vkt_shader(t, vs), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = vkt_shader(t, fs), .pName = "main" } };
   VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
   VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = topo };
   VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
   VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1 };
   VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1 };
   VkPipelineColorBlendAttachmentState cba = { .colorWriteMask = 0xf };
   VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba };
   VkDynamicState ds[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
   VkPipelineDynamicStateCreateInfo dyn = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = ds };
   VkPipelineRenderingCreateInfo rci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt };
   VkGraphicsPipelineCreateInfo gci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &rci, .stageCount = 2, .pStages = st,
      .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vps, .pRasterizationState = &rs, .pMultisampleState = &ms,
      .pColorBlendState = &cb, .pDynamicState = &dyn, .layout = layout };
   VkPipeline p; VKR(t->vkCreateGraphicsPipelines(t->dev, VK_NULL_HANDLE, 1, &gci, NULL, &p));
   return p;
}

static VkPipelineLayout vkt_empty_layout(struct vkt *t)
{
   VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_ALL, .size = 128 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout l; VKR(t->vkCreatePipelineLayout(t->dev, &plci, NULL, &l));
   return l;
}

static int vkt_done(struct vkt *t, const char *name, int checks)
{
   printf("END %s checks=%d fail=%d gpu=%d\n", name, checks, vkt_fail, t->gpu);
   return vkt_fail ? 1 : 0;
}
#endif

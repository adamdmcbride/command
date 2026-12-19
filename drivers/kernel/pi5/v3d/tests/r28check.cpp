// r28check: driver-side checks for the r28 v3d series with the perf lane's Mesa (kernel 0010 + Mesa 0006, 0005).
//   egl-prio        EGL_IMG_context_priority: offered, the granted level of LOW/MEDIUM/HIGH contexts, and a clear +
//                   readback in a LOW and a MEDIUM context that share the display (one screen fd).
//   vk-prio         VK_KHR_global_priority: the queue family's level list, a LOW device works (16 MiB vkCmdFillBuffer,
//                   checked word by word), a level the list does not offer gives VK_ERROR_NOT_PERMITTED.
//   flood N         0005 timing: N GL clear+glFlush submits without waiting (an offscreen client that never waits).
//                   Prints total time, submits per second and the glFlush latency p50/p99/max. On r26 nothing
//                   blocks; with 0005 a flush blocks while 256 jobs are pending, so max latency rises and the
//                   total must not.
// Each check prints "CHECK <name>: PASS|FAIL|INFO <detail>"; exit status 1 if any FAIL.
// Build on the Pi: g++ -O2 -std=c++17 -Wall -Wextra r28check.cpp -o r28check -lEGL -lGLESv2 -lgbm -lvulkan
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl31.h>
#include <gbm.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace {
int failures = 0;
void check(const char *name, const char *verdict, const std::string &detail) {
  printf("CHECK %s: %s %s\n", name, verdict, detail.c_str());
  fflush(stdout);
  if (!strcmp(verdict, "FAIL")) failures++;
}
using clk = std::chrono::steady_clock;
double ms_since(clk::time_point t) { return std::chrono::duration<double, std::milli>(clk::now() - t).count(); }

struct Egl {
  int fd = -1;
  gbm_device *gbm = nullptr;
  EGLDisplay dpy = EGL_NO_DISPLAY;
  bool init() {
    fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    gbm = gbm_create_device(fd);
    auto get = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    if (!gbm || !get) return false;
    dpy = get(EGL_PLATFORM_GBM_KHR, gbm, nullptr);
    EGLint ma, mi;
    return dpy != EGL_NO_DISPLAY && eglInitialize(dpy, &ma, &mi) && eglBindAPI(EGL_OPENGL_ES_API);
  }
  ~Egl() {
    if (dpy != EGL_NO_DISPLAY) eglTerminate(dpy);
    if (gbm) gbm_device_destroy(gbm);
    if (fd >= 0) close(fd);
  }
  bool has(const char *ext) const {
    const char *e = eglQueryString(dpy, EGL_EXTENSIONS);
    return e && strstr(e, ext);
  }
  EGLContext context(EGLint level) {  // level 0: no priority attribute
    EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE, EGL_NONE, EGL_NONE};
    if (level) { a[4] = EGL_CONTEXT_PRIORITY_LEVEL_IMG; a[5] = level; }
    return eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  }
};

const char *level_name(EGLint l) {
  switch (l) {
  case EGL_CONTEXT_PRIORITY_LOW_IMG: return "LOW";
  case EGL_CONTEXT_PRIORITY_MEDIUM_IMG: return "MEDIUM";
  case EGL_CONTEXT_PRIORITY_HIGH_IMG: return "HIGH";
  default: return "?";
  }
}

// Clears a 256x256 RGBA8 FBO to a colour and reads one row back. Returns the number of wrong pixels, -1 on error.
int clear_readback(uint32_t rgba) {
  GLuint tex, fb;
  glGenTextures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 256, 256);
  glGenFramebuffers(1, &fb);
  glBindFramebuffer(GL_FRAMEBUFFER, fb);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return -1;
  glClearColor((rgba & 0xff) / 255.f, ((rgba >> 8) & 0xff) / 255.f, ((rgba >> 16) & 0xff) / 255.f, (rgba >> 24) / 255.f);
  glClear(GL_COLOR_BUFFER_BIT);
  std::vector<uint32_t> px(256 * 256);
  glReadPixels(0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
  int bad = 0;
  for (uint32_t p : px) bad += p != rgba;
  glDeleteFramebuffers(1, &fb);
  glDeleteTextures(1, &tex);
  return glGetError() == GL_NO_ERROR ? bad : -1;
}

void egl_prio() {
  Egl e;
  if (!e.init()) { check("egl-init", "FAIL", "no GBM EGL display"); return; }
  printf("GL %s\n", eglQueryString(e.dpy, EGL_VERSION));
  bool has = e.has("EGL_IMG_context_priority");
  check("egl-prio-ext", has ? "PASS" : "FAIL", has ? "EGL_IMG_context_priority offered" : "EGL_IMG_context_priority missing");
  if (!has) return;
  std::string got;
  EGLint want[] = {EGL_CONTEXT_PRIORITY_LOW_IMG, EGL_CONTEXT_PRIORITY_MEDIUM_IMG, EGL_CONTEXT_PRIORITY_HIGH_IMG};
  EGLint granted[3] = {};
  for (int i = 0; i < 3; i++) {
    EGLContext c = e.context(want[i]);
    if (c == EGL_NO_CONTEXT) { check("egl-prio-levels", "FAIL", std::string("context failed for ") + level_name(want[i])); return; }
    eglQueryContext(e.dpy, c, EGL_CONTEXT_PRIORITY_LEVEL_IMG, &granted[i]);
    got += std::string(level_name(want[i])) + "->" + level_name(granted[i]) + " ";
    eglDestroyContext(e.dpy, c);
  }
  // LOW and MEDIUM must be granted as asked; HIGH is granted only with CAP_SYS_NICE (else MEDIUM).
  bool ok = granted[0] == EGL_CONTEXT_PRIORITY_LOW_IMG && granted[1] == EGL_CONTEXT_PRIORITY_MEDIUM_IMG &&
            (granted[2] == EGL_CONTEXT_PRIORITY_HIGH_IMG || granted[2] == EGL_CONTEXT_PRIORITY_MEDIUM_IMG);
  check("egl-prio-levels", ok ? "PASS" : "FAIL", got);
  // Two contexts of one display (one screen fd): a LOW one, then a MEDIUM one, then the LOW one again.
  EGLContext lo = e.context(EGL_CONTEXT_PRIORITY_LOW_IMG), med = e.context(EGL_CONTEXT_PRIORITY_MEDIUM_IMG);
  int b1 = -1, b2 = -1, b3 = -1;
  if (eglMakeCurrent(e.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, lo)) b1 = clear_readback(0xff2040c0u);
  if (eglMakeCurrent(e.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, med)) b2 = clear_readback(0x80ff1020u);
  if (eglMakeCurrent(e.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, lo)) b3 = clear_readback(0x00112233u);
  eglMakeCurrent(e.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  eglDestroyContext(e.dpy, lo);
  eglDestroyContext(e.dpy, med);
  char d[128];
  snprintf(d, sizeof d, "wrong pixels: LOW %d, MEDIUM %d, LOW again %d (of 65536 each)", b1, b2, b3);
  check("egl-prio-render", b1 == 0 && b2 == 0 && b3 == 0 ? "PASS" : "FAIL", d);
}

void flood(int n) {
  Egl e;
  if (!e.init()) { check("flood", "FAIL", "no GBM EGL display"); return; }
  EGLContext c = e.context(0);
  if (!eglMakeCurrent(e.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { check("flood", "FAIL", "makecurrent"); return; }
  GLuint tex, fb;
  glGenTextures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 1024, 1024);
  glGenFramebuffers(1, &fb);
  glBindFramebuffer(GL_FRAMEBUFFER, fb);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
  glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); glFinish();
  std::vector<double> lat(n);
  auto t0 = clk::now();
  for (int i = 0; i < n; i++) {
    glClearColor((i & 255) / 255.f, 0.5f, 0.25f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    auto t = clk::now();
    glFlush();
    lat[i] = ms_since(t);
  }
  double submit_ms = ms_since(t0);
  glFinish();
  double total = ms_since(t0);
  uint32_t px = 0;
  glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &px);
  std::sort(lat.begin(), lat.end());
  char d[256];
  snprintf(d, sizeof d, "%d submits: loop %.1f ms, total %.1f ms, %.0f submits/s; glFlush p50 %.3f p99 %.3f max %.2f ms; "
           "last pixel 0x%08x (want 0xff4080%02x)", n, submit_ms, total, n * 1000.0 / total, lat[n / 2], lat[n * 99 / 100],
           lat[n - 1], px, (n - 1) & 255);
  bool ok = glGetError() == GL_NO_ERROR && (px & 0xff) == uint32_t((n - 1) & 255);
  check("flood", ok ? "INFO" : "FAIL", d);
  glDeleteFramebuffers(1, &fb); glDeleteTextures(1, &tex);
  eglMakeCurrent(e.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  eglDestroyContext(e.dpy, c);
}

const char *vk_level(VkQueueGlobalPriorityKHR p) {
  switch (p) {
  case VK_QUEUE_GLOBAL_PRIORITY_LOW_KHR: return "LOW";
  case VK_QUEUE_GLOBAL_PRIORITY_MEDIUM_KHR: return "MEDIUM";
  case VK_QUEUE_GLOBAL_PRIORITY_HIGH_KHR: return "HIGH";
  case VK_QUEUE_GLOBAL_PRIORITY_REALTIME_KHR: return "REALTIME";
  default: return "?";
  }
}

VkResult make_device(VkPhysicalDevice pd, VkQueueGlobalPriorityKHR prio, VkDevice *dev) {
  float qp = 1.0f;
  VkDeviceQueueGlobalPriorityCreateInfoKHR pi{}; pi.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO_KHR;
  pi.globalPriority = prio;
  VkDeviceQueueCreateInfo q{}; q.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO; q.pNext = &pi;
  q.queueFamilyIndex = 0; q.queueCount = 1; q.pQueuePriorities = &qp;
  const char *ext = VK_KHR_GLOBAL_PRIORITY_EXTENSION_NAME;
  VkDeviceCreateInfo ci{}; ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  ci.queueCreateInfoCount = 1; ci.pQueueCreateInfos = &q; ci.enabledExtensionCount = 1; ci.ppEnabledExtensionNames = &ext;
  return vkCreateDevice(pd, &ci, nullptr, dev);
}

// 16 MiB vkCmdFillBuffer on the device's queue, then every word checked on the host.
std::string vk_fill(VkPhysicalDevice pd, VkDevice dev, bool &ok) {
  ok = false;
  const VkDeviceSize size = 16 << 20; const uint32_t value = 0x5a3c9617u;
  VkBufferCreateInfo bi{}; bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bi.size = size; bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  VkBuffer buf; if (vkCreateBuffer(dev, &bi, nullptr, &buf)) return "buffer";
  VkMemoryRequirements mr; vkGetBufferMemoryRequirements(dev, buf, &mr);
  VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd, &mp);
  uint32_t type = ~0u;
  for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
    if ((mr.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
        (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) { type = i; break; }
  VkMemoryAllocateInfo ai{}; ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO; ai.allocationSize = mr.size; ai.memoryTypeIndex = type;
  VkDeviceMemory mem; if (type == ~0u || vkAllocateMemory(dev, &ai, nullptr, &mem)) return "memory";
  vkBindBufferMemory(dev, buf, mem, 0);
  uint32_t *map; vkMapMemory(dev, mem, 0, size, 0, (void **)&map); memset(map, 0, size);
  VkCommandPoolCreateInfo pci{}; pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO; pci.queueFamilyIndex = 0;
  VkCommandPool pool; vkCreateCommandPool(dev, &pci, nullptr, &pool);
  VkCommandBufferAllocateInfo cai{}; cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO; cai.commandPool = pool; cai.commandBufferCount = 1;
  VkCommandBuffer cb; vkAllocateCommandBuffers(dev, &cai, &cb);
  VkCommandBufferBeginInfo bgi{}; bgi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO; vkBeginCommandBuffer(cb, &bgi);
  vkCmdFillBuffer(cb, buf, 0, size, value);
  VkMemoryBarrier mb{}; mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER; mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
  vkEndCommandBuffer(cb);
  VkQueue q; vkGetDeviceQueue(dev, 0, 0, &q);
  VkSubmitInfo si{}; si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
  auto t = clk::now();
  VkResult r = vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE);
  if (r == VK_SUCCESS) r = vkQueueWaitIdle(q);
  double ms = ms_since(t);
  size_t bad = 0;
  for (size_t i = 0; i < size / 4; i++) bad += map[i] != value;
  vkDestroyCommandPool(dev, pool, nullptr); vkUnmapMemory(dev, mem); vkFreeMemory(dev, mem, nullptr); vkDestroyBuffer(dev, buf, nullptr);
  char d[128]; snprintf(d, sizeof d, "submit %d, %zu of %zu words wrong, %.2f ms", int(r), bad, size_t(size / 4), ms);
  ok = r == VK_SUCCESS && bad == 0;
  return d;
}

void vk_prio() {
  VkApplicationInfo app{}; app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO; app.apiVersion = VK_API_VERSION_1_3;
  VkInstanceCreateInfo ici{}; ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO; ici.pApplicationInfo = &app;
  VkInstance inst; if (vkCreateInstance(&ici, nullptr, &inst)) { check("vk-init", "FAIL", "instance"); return; }
  uint32_t n = 1; VkPhysicalDevice pd;
  vkEnumeratePhysicalDevices(inst, &n, &pd);
  if (!n) { check("vk-init", "FAIL", "no device"); vkDestroyInstance(inst, nullptr); return; }
  VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(pd, &pp);
  printf("VK %s driver 0x%x\n", pp.deviceName, pp.driverVersion);
  VkQueueFamilyGlobalPriorityPropertiesKHR gp{}; gp.sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_GLOBAL_PRIORITY_PROPERTIES_KHR;
  VkQueueFamilyProperties2 qf{}; qf.sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2; qf.pNext = &gp;
  uint32_t nq = 1; vkGetPhysicalDeviceQueueFamilyProperties2(pd, &nq, &qf);
  std::string list; bool low = false, high = false;
  for (uint32_t i = 0; i < gp.priorityCount; i++) {
    list += std::string(vk_level(gp.priorities[i])) + " ";
    low |= gp.priorities[i] == VK_QUEUE_GLOBAL_PRIORITY_LOW_KHR;
    high |= gp.priorities[i] == VK_QUEUE_GLOBAL_PRIORITY_HIGH_KHR;
  }
  check("vk-prio-list", low ? "PASS" : "FAIL", "queue family 0 offers " + list);
  VkDevice dev;
  VkResult r = make_device(pd, VK_QUEUE_GLOBAL_PRIORITY_LOW_KHR, &dev);
  if (r) check("vk-prio-low", "FAIL", "vkCreateDevice LOW returned " + std::to_string(r));
  else { bool ok; std::string d = vk_fill(pd, dev, ok); check("vk-prio-low", ok ? "PASS" : "FAIL", "LOW device fill: " + d); vkDestroyDevice(dev, nullptr); }
  r = make_device(pd, VK_QUEUE_GLOBAL_PRIORITY_MEDIUM_KHR, &dev);
  if (r) check("vk-prio-medium", "FAIL", "vkCreateDevice MEDIUM returned " + std::to_string(r));
  else { bool ok; std::string d = vk_fill(pd, dev, ok); check("vk-prio-medium", ok ? "PASS" : "FAIL", "MEDIUM device fill: " + d); vkDestroyDevice(dev, nullptr); }
  r = make_device(pd, VK_QUEUE_GLOBAL_PRIORITY_HIGH_KHR, &dev);
  bool ok = high ? r == VK_SUCCESS : r == VK_ERROR_NOT_PERMITTED;
  check("vk-prio-high", ok ? "PASS" : "FAIL", std::string("HIGH ") + (high ? "offered" : "not offered") + ", vkCreateDevice returned " + std::to_string(r));
  if (r == VK_SUCCESS) vkDestroyDevice(dev, nullptr);
  vkDestroyInstance(inst, nullptr);
}
}  // namespace

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: r28check egl-prio | vk-prio | flood N\n"); return 2; }
  std::string m = argv[1];
  if (m == "egl-prio") egl_prio();
  else if (m == "vk-prio") vk_prio();
  else if (m == "flood") flood(argc > 2 ? atoi(argv[2]) : 3000);
  else { fprintf(stderr, "unknown check %s\n", argv[1]); return 2; }
  return failures ? 1 : 0;
}

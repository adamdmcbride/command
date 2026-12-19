// framelog: per-frame present timestamps for GL (EGL) and Vulkan apps, for frame-time percentiles.
//
// GL:     LD_PRELOAD=libframelog.so  (interposes eglSwapBuffers, eglSwapBuffersWithDamage{KHR,EXT},
//         and dlsym/eglGetProcAddress so apps that load EGL at run time are caught too).
// Vulkan: VK_LAYER_PATH=<dir with framelog.json> VK_INSTANCE_LAYERS=VK_LAYER_COMMAND_framelog
// Output: FRAMELOG=<file>; one CLOCK_MONOTONIC nanosecond timestamp per present, written at exit.
// No drawing, no GPU work, one clock read and one store per frame.
#include <dlfcn.h>
#include <time.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>
#include <EGL/egl.h>
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>

namespace {
struct Log {
  std::vector<unsigned long long> t;
  std::mutex m;
  Log() { t.reserve(1 << 20); }
  ~Log() {
    const char *f = getenv("FRAMELOG");
    if (!f || t.empty()) return;
    if (FILE *o = fopen(f, "w")) {
      for (auto v : t) fprintf(o, "%llu\n", v);
      fclose(o);
    }
  }
  void mark() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    std::lock_guard<std::mutex> g(m);
    t.push_back((unsigned long long)ts.tv_sec * 1000000000ull + ts.tv_nsec);
  }
};
Log &log() { static Log l; return l; }

using dlsym_fn = void *(*)(void *, const char *);
dlsym_fn real_dlsym() {
  static dlsym_fn f = reinterpret_cast<dlsym_fn>(dlvsym(RTLD_NEXT, "dlsym", "GLIBC_2.34"));
  if (!f) f = reinterpret_cast<dlsym_fn>(dlvsym(RTLD_NEXT, "dlsym", "GLIBC_2.2.5"));
  return f;
}
void *egl_lib() {
  static void *h = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
  return h;
}
template <class F> F next(const char *n) { return reinterpret_cast<F>(real_dlsym()(egl_lib(), n)); }
}  // namespace

extern "C" {
__attribute__((visibility("default"))) EGLBoolean eglSwapBuffers(EGLDisplay d, EGLSurface s) {
  static auto f = next<EGLBoolean (*)(EGLDisplay, EGLSurface)>("eglSwapBuffers");
  log().mark();
  return f(d, s);
}
__attribute__((visibility("default"))) EGLBoolean eglSwapBuffersWithDamageKHR(EGLDisplay d, EGLSurface s, EGLint *r, EGLint n) {
  static auto f = next<EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint *, EGLint)>("eglSwapBuffersWithDamageKHR");
  if (!f) f = reinterpret_cast<EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint *, EGLint)>(
      next<void *(*)(const char *)>("eglGetProcAddress")("eglSwapBuffersWithDamageKHR"));
  log().mark();
  return f(d, s, r, n);
}
__attribute__((visibility("default"))) EGLBoolean eglSwapBuffersWithDamageEXT(EGLDisplay d, EGLSurface s, EGLint *r, EGLint n) {
  static auto f = reinterpret_cast<EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint *, EGLint)>(
      next<void *(*)(const char *)>("eglGetProcAddress")("eglSwapBuffersWithDamageEXT"));
  log().mark();
  return f(d, s, r, n);
}
static void *swap_override(const char *n) {
  if (!n) return nullptr;
  if (!strcmp(n, "eglSwapBuffers")) return reinterpret_cast<void *>(&eglSwapBuffers);
  if (!strcmp(n, "eglSwapBuffersWithDamageKHR")) return reinterpret_cast<void *>(&eglSwapBuffersWithDamageKHR);
  if (!strcmp(n, "eglSwapBuffersWithDamageEXT")) return reinterpret_cast<void *>(&eglSwapBuffersWithDamageEXT);
  return nullptr;
}
__attribute__((visibility("default"))) __eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *n) {
  using gpa = __eglMustCastToProperFunctionPointerType (*)(const char *);
  if (void *o = swap_override(n)) return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(o);
  static auto f = next<gpa>("eglGetProcAddress");
  return f(n);
}
__attribute__((visibility("default"))) void *dlsym(void *h, const char *n) {
  if (getenv("FRAMELOG_GL") && (h != RTLD_NEXT))
    if (void *o = (n && !strcmp(n, "eglGetProcAddress")) ? reinterpret_cast<void *>(&eglGetProcAddress) : swap_override(n))
      return o;
  return real_dlsym()(h, n);
}
}

// ---------------- Vulkan layer ----------------
namespace {
std::mutex vk_m;
std::unordered_map<void *, PFN_vkGetInstanceProcAddr> inst_gipa;  // key: dispatch table pointer
std::unordered_map<void *, PFN_vkGetDeviceProcAddr> dev_gdpa;
std::unordered_map<void *, PFN_vkQueuePresentKHR> dev_present;
inline void *key(const void *h) { return *reinterpret_cast<void *const *>(h); }

VKAPI_ATTR VkResult VKAPI_CALL fl_CreateInstance(const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *a, VkInstance *out) {
  auto *li = reinterpret_cast<VkLayerInstanceCreateInfo *>(const_cast<void *>(ci->pNext));
  while (li && !(li->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO && li->function == VK_LAYER_LINK_INFO))
    li = reinterpret_cast<VkLayerInstanceCreateInfo *>(const_cast<void *>(li->pNext));
  if (!li) return VK_ERROR_INITIALIZATION_FAILED;
  PFN_vkGetInstanceProcAddr gipa = li->u.pLayerInfo->pfnNextGetInstanceProcAddr;
  li->u.pLayerInfo = li->u.pLayerInfo->pNext;
  auto create = reinterpret_cast<PFN_vkCreateInstance>(gipa(VK_NULL_HANDLE, "vkCreateInstance"));
  VkResult r = create(ci, a, out);
  if (r == VK_SUCCESS) { std::lock_guard<std::mutex> g(vk_m); inst_gipa[key(*out)] = gipa; }
  return r;
}
VKAPI_ATTR VkResult VKAPI_CALL fl_CreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *a, VkDevice *out) {
  auto *li = reinterpret_cast<VkLayerDeviceCreateInfo *>(const_cast<void *>(ci->pNext));
  while (li && !(li->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO && li->function == VK_LAYER_LINK_INFO))
    li = reinterpret_cast<VkLayerDeviceCreateInfo *>(const_cast<void *>(li->pNext));
  if (!li) return VK_ERROR_INITIALIZATION_FAILED;
  PFN_vkGetInstanceProcAddr gipa = li->u.pLayerInfo->pfnNextGetInstanceProcAddr;
  PFN_vkGetDeviceProcAddr gdpa = li->u.pLayerInfo->pfnNextGetDeviceProcAddr;
  li->u.pLayerInfo = li->u.pLayerInfo->pNext;
  auto create = reinterpret_cast<PFN_vkCreateDevice>(gipa(VK_NULL_HANDLE, "vkCreateDevice"));
  VkResult r = create(pd, ci, a, out);
  if (r == VK_SUCCESS) {
    std::lock_guard<std::mutex> g(vk_m);
    dev_gdpa[key(*out)] = gdpa;
    dev_present[key(*out)] = reinterpret_cast<PFN_vkQueuePresentKHR>(gdpa(*out, "vkQueuePresentKHR"));
  }
  return r;
}
VKAPI_ATTR VkResult VKAPI_CALL fl_QueuePresentKHR(VkQueue q, const VkPresentInfoKHR *pi) {
  PFN_vkQueuePresentKHR f;
  { std::lock_guard<std::mutex> g(vk_m); f = dev_present[key(q)]; }  // queues share the device's dispatch table
  log().mark();
  return f(q, pi);
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fl_GetDeviceProcAddr(VkDevice d, const char *n);
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fl_GetInstanceProcAddr(VkInstance i, const char *n) {
  if (!strcmp(n, "vkGetInstanceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(&fl_GetInstanceProcAddr);
  if (!strcmp(n, "vkCreateInstance")) return reinterpret_cast<PFN_vkVoidFunction>(&fl_CreateInstance);
  if (!strcmp(n, "vkCreateDevice")) return reinterpret_cast<PFN_vkVoidFunction>(&fl_CreateDevice);
  if (!strcmp(n, "vkGetDeviceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(&fl_GetDeviceProcAddr);
  if (!i) return nullptr;
  PFN_vkGetInstanceProcAddr g;
  { std::lock_guard<std::mutex> l(vk_m); g = inst_gipa[key(i)]; }
  return g ? g(i, n) : nullptr;
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fl_GetDeviceProcAddr(VkDevice d, const char *n) {
  if (!strcmp(n, "vkGetDeviceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(&fl_GetDeviceProcAddr);
  if (!strcmp(n, "vkQueuePresentKHR")) return reinterpret_cast<PFN_vkVoidFunction>(&fl_QueuePresentKHR);
  PFN_vkGetDeviceProcAddr g;
  { std::lock_guard<std::mutex> l(vk_m); g = dev_gdpa[key(d)]; }
  return g ? g(d, n) : nullptr;
}
}  // namespace

extern "C" __attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL
vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v) {
  if (v->loaderLayerInterfaceVersion > 2) v->loaderLayerInterfaceVersion = 2;
  v->pfnGetInstanceProcAddr = fl_GetInstanceProcAddr;
  v->pfnGetDeviceProcAddr = fl_GetDeviceProcAddr;
  v->pfnGetPhysicalDeviceProcAddr = nullptr;
  return VK_SUCCESS;
}

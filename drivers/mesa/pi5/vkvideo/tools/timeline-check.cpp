// SPDX-License-Identifier: MIT
// Pi 5 Vulkan Video lane: r28 check for the v3d DRIVER_SYNCOBJ_TIMELINE patch
// (components/pi5/kernel/v3d/0001-v3d-syncobj-timeline.patch).
//
//  T1 DRM_CAP_SYNCOBJ_TIMELINE reads 1 on the v3d render node.
//  T2 generic timeline ioctls: TIMELINE_SIGNAL, QUERY, TIMELINE_WAIT (signalled,
//     unsignalled with timeout 0, WAIT_FOR_SUBMIT with a short timeout), TRANSFER
//     timeline->binary and binary->timeline.
//  T3 a v3d TFU job (64x64 8-bit SAND128 -> raster, the same job the video
//     path runs) through DRM_V3D_EXT_ID_MULTI_SYNC that waits on a timeline
//     point and signals another point; output checked sample by sample.
//  T4 two TFU jobs chained only by timeline points (A signals 11, B waits 11
//     and signals 12).
//  T5 a wait on a point nobody submitted: the submit must fail with EINVAL,
//     run nothing, and the next submit must work.
//  T6 point 0 (binary semantics) through multisync still works.
//  T7 Vulkan: with the kit's v3dv, a timeline semaphore is exportable as an
//     opaque fd. That is only possible on native DRM timelines, so it shows
//     that v3dv took the native path (on r26 it is emulated and not exportable).
//
// The TFU job is short and bounded; no shader runs. Build on the Pi:
//   g++ -O2 -std=c++17 -I. timeline-check.cpp -o timeline-check
//       $(pkg-config --cflags --libs libdrm) -lvulkan   (one line)
// (v3d_drm.h from Mesa include/drm-uapi next to the source.)
// Prints one RESULT line per test and "VERDICT pass" or "VERDICT fail N".
#include <cerrno>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <vector>
#include <xf86drm.h>
#include <vulkan/vulkan.h>
extern "C" {
#include "v3d_drm.h"
}

namespace {

constexpr uint32_t TFU_ICFG_OTYPE_SHIFT = 16;
constexpr uint32_t TFU_ICFG_IFORMAT_SHIFT = 23;
constexpr uint32_t TFU_ICFG_FORMAT_SAND = 1;
constexpr uint32_t TFU_ICFG_SVSWIZ_SHIFT = 28;
constexpr uint32_t TFU_ICFG_ICFMT_SHIFT = 8;
constexpr uint32_t TFU_ICFMT_8BIT = 1;
constexpr uint32_t TFU_IOC_STRIDE_SHIFT = 16;
constexpr uint32_t TEX_R8 = 0;
constexpr uint32_t W = 64, H = 64;

int fd = -1;
int failures = 0;

void result(const char *name, bool ok, const char *detail = "")
{
   std::printf("RESULT %s %s %s\n", name, ok ? "pass" : "FAIL", detail);
   if (!ok)
      failures++;
}

struct Bo {
   uint32_t handle = 0, offset = 0, size = 0;
   uint8_t *map = nullptr;
};

bool bo_new(Bo &b, uint32_t size)
{
   drm_v3d_create_bo c{};
   c.size = size;
   if (drmIoctl(fd, DRM_IOCTL_V3D_CREATE_BO, &c))
      return false;
   drm_v3d_mmap_bo m{};
   m.handle = c.handle;
   if (drmIoctl(fd, DRM_IOCTL_V3D_MMAP_BO, &m))
      return false;
   void *p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, m.offset);
   if (p == MAP_FAILED)
      return false;
   b.handle = c.handle;
   b.offset = c.offset;
   b.size = size;
   b.map = static_cast<uint8_t *>(p);
   return true;
}

uint8_t pat(uint32_t x, uint32_t y, uint32_t seed)
{
   return static_cast<uint8_t>(x * 7 + y * 13 + seed * 101);
}

Bo src, dst;

void fill_src(uint32_t seed)
{
   // SAND128 with a column height of H: one 128-byte column holds the 64-wide plane.
   for (uint32_t y = 0; y < H; y++)
      for (uint32_t x = 0; x < W; x++)
         src.map[y * 128 + x] = pat(x, y, seed);
   std::memset(dst.map, 0xee, dst.size);
}

uint32_t check_dst(uint32_t seed)
{
   uint32_t bad = 0;
   for (uint32_t y = 0; y < H; y++)
      for (uint32_t x = 0; x < W; x++)
         if (dst.map[y * W + x] != pat(x, y, seed))
            bad++;
   return bad;
}

// Returns the ioctl's errno (0 on success).
int submit_tfu(const std::vector<drm_v3d_sem> &in, const std::vector<drm_v3d_sem> &out)
{
   drm_v3d_multi_sync ms{};
   ms.base.id = DRM_V3D_EXT_ID_MULTI_SYNC;
   ms.in_syncs = reinterpret_cast<uintptr_t>(in.data());
   ms.out_syncs = reinterpret_cast<uintptr_t>(out.data());
   ms.in_sync_count = in.size();
   ms.out_sync_count = out.size();
   ms.wait_stage = V3D_TFU;

   drm_v3d_submit_tfu t{};
   t.iia = src.offset;
   t.iis = H;
   t.ioa = dst.offset;
   t.ios = (H << 16) | W;
   t.bo_handles[0] = dst.handle;
   t.bo_handles[1] = src.handle;
   t.icfg = (15u << TFU_ICFG_SVSWIZ_SHIFT) | (TFU_ICFG_FORMAT_SAND << TFU_ICFG_IFORMAT_SHIFT) |
            (TEX_R8 << TFU_ICFG_OTYPE_SHIFT) | (TFU_ICFMT_8BIT << TFU_ICFG_ICFMT_SHIFT);
   t.v71.ioc = W << TFU_IOC_STRIDE_SHIFT;
   t.flags = DRM_V3D_SUBMIT_EXTENSION;
   t.extensions = reinterpret_cast<uintptr_t>(&ms);
   return drmIoctl(fd, DRM_IOCTL_V3D_SUBMIT_TFU, &t) ? errno : 0;
}

drm_v3d_sem sem(uint32_t handle, uint64_t point)
{
   drm_v3d_sem s{};
   s.handle = handle;
   s.point = point;
   return s;
}

int64_t abs_timeout_ns(int64_t rel_ns)
{
   timespec ts;
   clock_gettime(CLOCK_MONOTONIC, &ts);
   return ts.tv_sec * 1000000000ll + ts.tv_nsec + rel_ns;
}

bool wait_point(uint32_t h, uint64_t point, int64_t rel_ns = 2000000000ll)
{
   return drmSyncobjTimelineWait(fd, &h, &point, 1, abs_timeout_ns(rel_ns),
                                 DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL, nullptr) == 0;
}

uint64_t query(uint32_t h)
{
   uint64_t v = ~0ull;
   if (drmSyncobjQuery(fd, &h, &v, 1))
      return ~0ull;
   return v;
}

void vulkan_check()
{
   VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
   app.apiVersion = VK_API_VERSION_1_2;
   VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
   ici.pApplicationInfo = &app;
   VkInstance inst;
   if (vkCreateInstance(&ici, nullptr, &inst) != VK_SUCCESS) {
      result("T7-vulkan-native-timeline", false, "vkCreateInstance failed");
      return;
   }
   uint32_t n = 0;
   vkEnumeratePhysicalDevices(inst, &n, nullptr);
   std::vector<VkPhysicalDevice> pds(n);
   vkEnumeratePhysicalDevices(inst, &n, pds.data());
   bool found = false;
   for (VkPhysicalDevice pd : pds) {
      VkPhysicalDeviceProperties p;
      vkGetPhysicalDeviceProperties(pd, &p);
      if (!std::strstr(p.deviceName, "V3D"))
         continue;
      found = true;
      VkSemaphoreTypeCreateInfo ti{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
      ti.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
      VkPhysicalDeviceExternalSemaphoreInfo ei{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO};
      ei.pNext = &ti;
      ei.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
      VkExternalSemaphoreProperties ep{VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
      vkGetPhysicalDeviceExternalSemaphoreProperties(pd, &ei, &ep);
      bool exportable = ep.externalSemaphoreFeatures & VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT;
      char d[320];
      std::snprintf(d, sizeof d, "device=\"%s\" timeline opaque-fd features=0x%x", p.deviceName,
                    ep.externalSemaphoreFeatures);
      result("T7-vulkan-native-timeline", exportable, d);
   }
   if (!found)
      result("T7-vulkan-native-timeline", false, "no V3D device");
   vkDestroyInstance(inst, nullptr);
}

} // namespace

int main(int argc, char **argv)
{
   bool vulkan = !(argc > 1 && !std::strcmp(argv[1], "--drm-only"));
   fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
   drmVersionPtr v = fd >= 0 ? drmGetVersion(fd) : nullptr;
   if (!v || std::strcmp(v->name, "v3d")) {
      std::fprintf(stderr, "renderD128 is not v3d\n");
      return 2;
   }
   drmFreeVersion(v);

   uint64_t cap = 0;
   int r = drmGetCap(fd, DRM_CAP_SYNCOBJ_TIMELINE, &cap);
   char d[200];
   std::snprintf(d, sizeof d, "rc=%d value=%" PRIu64, r, cap);
   result("T1-cap-syncobj-timeline", r == 0 && cap == 1, d);
   if (cap != 1) {
      std::printf("VERDICT fail %d (kernel without timeline support; later tests skipped)\n", failures);
      return 1;
   }

   // T2: generic ioctls
   uint32_t tl = 0, bin = 0;
   bool ok = !drmSyncobjCreate(fd, 0, &tl) && !drmSyncobjCreate(fd, 0, &bin);
   uint64_t p3 = 3;
   ok = ok && !drmSyncobjTimelineSignal(fd, &tl, &p3, 1);
   uint64_t q = query(tl);
   bool t2a = ok && q == 3 && wait_point(tl, 3);
   uint64_t p7 = 7;
   int wr = drmSyncobjTimelineWait(fd, &tl, &p7, 1, 0, DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL, nullptr);
   int wr2 = drmSyncobjTimelineWait(fd, &tl, &p7, 1, abs_timeout_ns(20000000),
                                    DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL |
                                       DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT,
                                    nullptr);
   bool t2b = wr != 0 && wr2 != 0;
   bool t2c = !drmSyncobjTransfer(fd, bin, 0, tl, 3, 0) &&
              !drmSyncobjWait(fd, &bin, 1, abs_timeout_ns(1000000000), 0, nullptr);
   bool t2d = !drmSyncobjTransfer(fd, tl, 5, bin, 0, 0) && query(tl) == 5 && wait_point(tl, 5);
   std::snprintf(d, sizeof d, "signal/query=%d unsignalled-waits-fail=%d transfer-t2b=%d transfer-b2t=%d (query=%" PRIu64 ")",
                 t2a, t2b, t2c, t2d, q);
   result("T2-generic-timeline-ioctls", t2a && t2b && t2c && t2d, d);

   if (!bo_new(src, 128 * H) || !bo_new(dst, W * H)) {
      result("T3-bo", false, "bo alloc failed");
      std::printf("VERDICT fail %d\n", failures);
      return 1;
   }

   // T3: job waits on tl2@1 (signalled by the CPU) and signals tl@10.
   uint32_t tl2 = 0;
   drmSyncobjCreate(fd, 0, &tl2);
   uint64_t p1 = 1;
   drmSyncobjTimelineSignal(fd, &tl2, &p1, 1);
   fill_src(1);
   int e = submit_tfu({sem(tl2, 1)}, {sem(tl, 10)});
   bool done = e == 0 && wait_point(tl, 10);
   uint32_t bad = done ? check_dst(1) : ~0u;
   std::snprintf(d, sizeof d, "errno=%d signalled=%d query=%" PRIu64 " bad=%u", e, done, query(tl), bad);
   result("T3-multisync-wait-and-signal-points", e == 0 && done && bad == 0 && query(tl) == 10, d);

   // T4: A signals 11, B waits 11 and signals 12.
   fill_src(2);
   int ea = submit_tfu({}, {sem(tl, 11)});
   int eb = submit_tfu({sem(tl, 11)}, {sem(tl, 12)});
   done = ea == 0 && eb == 0 && wait_point(tl, 12);
   bad = done ? check_dst(2) : ~0u;
   std::snprintf(d, sizeof d, "errno=%d,%d signalled=%d query=%" PRIu64 " bad=%u", ea, eb, done, query(tl), bad);
   result("T4-chained-points", done && bad == 0 && query(tl) == 12, d);

   // T5: wait on an unsubmitted point.
   uint32_t probe = 0;
   drmSyncobjCreate(fd, 0, &probe);
   fill_src(3);
   int eu = submit_tfu({sem(tl, 99)}, {sem(probe, 1)});
   bool ran = wait_point(probe, 1, 200000000ll) || check_dst(3) == 0;
   fill_src(4);
   int en = submit_tfu({}, {sem(probe, 2)});
   bool next = en == 0 && wait_point(probe, 2) && check_dst(4) == 0;
   std::snprintf(d, sizeof d, "errno=%d (want %d) job-ran=%d next-submit-ok=%d", eu, EINVAL, ran, next);
   result("T5-unsubmitted-point-fails-cleanly", eu == EINVAL && !ran && next, d);

   // T6: binary semantics through multisync (point 0).
   uint32_t b1 = 0, b2 = 0;
   drmSyncobjCreate(fd, DRM_SYNCOBJ_CREATE_SIGNALED, &b1);
   drmSyncobjCreate(fd, 0, &b2);
   fill_src(5);
   int e6 = submit_tfu({sem(b1, 0)}, {sem(b2, 0)});
   bool d6 = e6 == 0 && !drmSyncobjWait(fd, &b2, 1, abs_timeout_ns(2000000000), 0, nullptr);
   bad = d6 ? check_dst(5) : ~0u;
   std::snprintf(d, sizeof d, "errno=%d signalled=%d bad=%u", e6, d6, bad);
   result("T6-binary-point0", d6 && bad == 0, d);

   if (vulkan)
      vulkan_check();

   if (failures)
      std::printf("VERDICT fail %d\n", failures);
   else
      std::printf("VERDICT pass\n");
   return failures ? 1 : 0;
}

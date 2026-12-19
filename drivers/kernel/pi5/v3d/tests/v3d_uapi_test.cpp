// v3d_uapi_test: IGT-style checks for the r28 v3d UAPI and behaviour (components/pi5/kernel/v3d).
//   tfu-ccol     TFU constant-colour fill (0003): every word of a 256x64 RGBA8UI raster gets the colour.
//   priority     DRM_V3D_PARAM_PRIORITY_MASK + DRM_V3D_SUBMIT_PRIORITY_* submit flags (0010): flag checks,
//                HIGH needs CAP_SYS_NICE, and a NORMAL job overtakes a queued LOW backlog, both from another
//                file and from the same file (priorities are per submission, not per file).
//   throttle     (0005) a file blocks at 256 pending jobs on a queue and resumes at 128 or fewer.
// Each subtest prints "SUBTEST <name>: PASS|FAIL|SKIP <detail>"; exit status 1 if any FAIL.
// Build on the Pi: g++ -O2 -std=c++17 -I<dir with the r28 v3d_drm.h> -I/usr/include/libdrm v3d_uapi_test.cpp -o v3d_uapi_test -ldrm
// Run (GPU job): flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 300 ./v3d_uapi_test [subtest...]
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>
#include <xf86drm.h>
#include "v3d_drm.h"

namespace {
using clk = std::chrono::steady_clock;
double ms_since(clk::time_point t) { return std::chrono::duration<double, std::milli>(clk::now() - t).count(); }

// TFU encodings for V3D 7.1 (Mesa src/broadcom/common/v3d_tfu.h, cle v3d_packet.xml).
constexpr uint32_t ICFG_OTYPE_SHIFT = 16, ICFG_IFORMAT_SHIFT = 23, ICFG_FORMAT_CONSTANT_COLOUR = 2;
constexpr uint32_t IOC_FORMAT_SHIFT = 12, IOC_FORMAT_RASTER = 0, IOC_STRIDE_SHIFT = 16;
constexpr uint32_t TEX_RGBA8UI = 101;

int failures = 0;
void report(const char *name, const char *verdict, const std::string &detail) {
  printf("SUBTEST %s: %s %s\n", name, verdict, detail.c_str()); fflush(stdout);
  if (!strcmp(verdict, "FAIL")) failures++;
}

int open_v3d() {
  for (int i = 128; i < 136; i++) {
    std::string p = "/dev/dri/renderD" + std::to_string(i);
    int fd = open(p.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) continue;
    drmVersionPtr v = drmGetVersion(fd);
    bool ok = v && !strcmp(v->name, "v3d");
    drmFreeVersion(v);
    if (ok) return fd;
    close(fd);
  }
  return -1;
}

struct Bo { uint32_t handle = 0, offset = 0, size = 0; uint32_t *map = nullptr; };
bool bo_create(int fd, uint32_t size, Bo &bo) {
  drm_v3d_create_bo c{}; c.size = size;
  if (drmIoctl(fd, DRM_IOCTL_V3D_CREATE_BO, &c)) return false;
  bo.handle = c.handle; bo.offset = c.offset; bo.size = size;
  drm_v3d_mmap_bo m{}; m.handle = c.handle;
  if (drmIoctl(fd, DRM_IOCTL_V3D_MMAP_BO, &m)) return false;
  void *p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, m.offset);
  if (p == MAP_FAILED) return false;
  bo.map = static_cast<uint32_t *>(p);
  return true;
}
void bo_free(int fd, Bo &bo) {
  if (bo.map) munmap(bo.map, bo.size);
  drm_gem_close g{}; g.handle = bo.handle; drmIoctl(fd, DRM_IOCTL_GEM_CLOSE, &g);
}
bool bo_wait(int fd, const Bo &bo, uint64_t ns) {
  drm_v3d_wait_bo w{}; w.handle = bo.handle; w.timeout_ns = ns;
  return drmIoctl(fd, DRM_IOCTL_V3D_WAIT_BO, &w) == 0;
}
bool get_param(int fd, uint32_t param, uint64_t &value) {
  drm_v3d_get_param p{}; p.param = param;
  if (drmIoctl(fd, DRM_IOCTL_V3D_GET_PARAM, &p)) return false;
  value = p.value; return true;
}

// One TFU constant-colour fill of width x height RGBA8UI pixels at bo.offset + byte_offset.
int tfu_fill(int fd, const Bo &bo, uint32_t byte_offset, uint32_t width, uint32_t height, uint32_t colour, uint32_t out_sync = 0,
             uint32_t flags = 0) {
  drm_v3d_submit_tfu t{};
  t.flags = flags;
  t.icfg = (ICFG_FORMAT_CONSTANT_COLOUR << ICFG_IFORMAT_SHIFT) | (TEX_RGBA8UI << ICFG_OTYPE_SHIFT);
  t.ioa = bo.offset + byte_offset;
  t.ios = (height << 16) | width;
  t.bo_handles[0] = bo.handle;
  t.out_sync = out_sync;
  t.v71.ioc = (IOC_FORMAT_RASTER << IOC_FORMAT_SHIFT) | (width << IOC_STRIDE_SHIFT);
  t.v71.ccol[0] = colour;
  return drmIoctl(fd, DRM_IOCTL_V3D_SUBMIT_TFU, &t) ? -errno : 0;
}

void test_tfu_ccol(int fd) {
  uint64_t has = 0;
  if (!get_param(fd, DRM_V3D_PARAM_SUPPORTS_TFU_CCOL, has) || !has) { report("tfu-ccol", "SKIP", "kernel has no TFU constant colour"); return; }
  const uint32_t w = 256, h = 64, colour = 0x11223344u;
  Bo bo; if (!bo_create(fd, w * h * 4, bo)) { report("tfu-ccol", "FAIL", "BO create/map failed"); return; }
  memset(bo.map, 0xa5, bo.size);
  int r = tfu_fill(fd, bo, 0, w, h, colour);
  if (r) { report("tfu-ccol", "FAIL", "submit returned " + std::to_string(r)); bo_free(fd, bo); return; }
  if (!bo_wait(fd, bo, 2000000000ull)) { report("tfu-ccol", "FAIL", "wait timed out"); bo_free(fd, bo); return; }
  uint32_t bad = 0, first = ~0u;
  for (uint32_t i = 0; i < w * h; i++) if (bo.map[i] != colour) { if (first == ~0u) first = i; bad++; }
  char d[128]; snprintf(d, sizeof d, "%u/%u words wrong (first at %d, value 0x%08x)", bad, w * h, int(first), first == ~0u ? 0 : bo.map[first]);
  report("tfu-ccol", bad ? "FAIL" : "PASS", d);
  // A nonzero pad must be rejected (0001).
  drm_v3d_submit_tfu t{}; t.v71.pad = 1; t.bo_handles[0] = bo.handle;
  int pr = drmIoctl(fd, DRM_IOCTL_V3D_SUBMIT_TFU, &t) ? errno : 0;
  report("tfu-v71-pad", pr == EINVAL ? "PASS" : "FAIL", "errno " + std::to_string(pr) + " (want EINVAL)");
  bo_free(fd, bo);
}

// Latency of one small NORMAL fill on fd_b while fd_a has `backlog` big fills queued with submit flags `flags_a`.
// fd_a == fd_b measures two priorities on one file.
double overtake_ms(int fd_a, int fd_b, uint32_t flags_a, int backlog) {
  Bo big, small;
  if (!bo_create(fd_a, 4 << 20, big) || !bo_create(fd_b, 4096, small)) return -1;
  for (int i = 0; i < backlog; i++) tfu_fill(fd_a, big, 0, 256, 4096, i, 0, flags_a);
  auto t = clk::now();
  tfu_fill(fd_b, small, 0, 256, 4, 7);
  bo_wait(fd_b, small, 10000000000ull);
  double ms = ms_since(t);
  bo_wait(fd_a, big, 30000000000ull);
  bo_free(fd_a, big); bo_free(fd_b, small);
  return ms;
}

void test_priority(int fd) {
  uint64_t mask = 0;
  if (!get_param(fd, DRM_V3D_PARAM_PRIORITY_MASK, mask)) { report("priority", "SKIP", "kernel has no priority UAPI"); return; }
  uint64_t has = 0;
  if (!get_param(fd, DRM_V3D_PARAM_SUPPORTS_TFU_CCOL, has) || !has) { report("priority", "SKIP", "kernel has no TFU constant colour"); return; }
  bool can_high = mask & (1u << DRM_V3D_PRIORITY_HIGH);
  char m[64]; snprintf(m, sizeof m, "mask 0x%llx%s", (unsigned long long)mask, can_high ? " (HIGH allowed)" : " (HIGH not allowed)");
  report("priority-mask", (mask & 3) == 3 ? "PASS" : "FAIL", m);
  // Flag checks with one tiny fill each: LOW and HIGH bits, the invalid value 3, and HIGH without permission.
  Bo bo; if (!bo_create(fd, 4096, bo)) { report("priority-flags", "FAIL", "BO create failed"); return; }
  int e1 = tfu_fill(fd, bo, 0, 256, 4, 1, 0, DRM_V3D_SUBMIT_PRIORITY_LOW);
  int e2 = tfu_fill(fd, bo, 0, 256, 4, 2, 0, 0);
  int e3 = tfu_fill(fd, bo, 0, 256, 4, 3, 0, DRM_V3D_SUBMIT_PRIORITY_MASK);
  int e4 = tfu_fill(fd, bo, 0, 256, 4, 4, 0, DRM_V3D_SUBMIT_PRIORITY_HIGH);
  bo_wait(fd, bo, 2000000000ull);
  bool ok = !e1 && !e2 && e3 == -EINVAL && (can_high ? e4 == 0 : e4 == -EACCES);
  char d[200]; snprintf(d, sizeof d, "low %d normal %d both-bits %d high %d", e1, e2, e3, e4);
  report("priority-flags", ok ? "PASS" : "FAIL", d);
  bo_free(fd, bo);
  int fd_b = open_v3d();
  if (fd_b < 0) { report("priority-overtake", "FAIL", "second open failed"); return; }
  const int backlog = 64;
  double same = overtake_ms(fd, fd_b, 0, backlog);
  double low = overtake_ms(fd, fd_b, DRM_V3D_SUBMIT_PRIORITY_LOW, backlog);
  snprintf(d, sizeof d, "other file: small job behind %d big jobs %.2f ms when equal, %.2f ms when the backlog is LOW", backlog, same, low);
  report("priority-overtake", (same > 0 && low > 0 && low * 4 < same) ? "PASS" : "FAIL", d);
  double same1 = overtake_ms(fd, fd, 0, backlog);
  double low1 = overtake_ms(fd, fd, DRM_V3D_SUBMIT_PRIORITY_LOW, backlog);
  snprintf(d, sizeof d, "same file: %.2f ms when equal, %.2f ms when the backlog is LOW", same1, low1);
  report("priority-overtake-same-fd", (same1 > 0 && low1 > 0 && low1 * 4 < same1) ? "PASS" : "FAIL", d);
  close(fd_b);
}

void test_throttle(int fd) {
  // 600 fills of 4 MiB, each with its own out-syncobj, submitted without waiting.
  const int n = 600;
  uint64_t has = 0;  // the load is TFU constant-colour fills, which need the CCOL kernel support
  if (!get_param(fd, DRM_V3D_PARAM_SUPPORTS_TFU_CCOL, has) || !has) { report("throttle", "SKIP", "kernel has no TFU constant colour"); return; }
  Bo bo; if (!bo_create(fd, 4 << 20, bo)) { report("throttle", "FAIL", "BO create failed"); return; }
  std::vector<uint32_t> sync(n);
  for (auto &s : sync) drmSyncobjCreate(fd, 0, &s);
  int blocked_at = -1, pending_after = -1; double blocked_ms = 0;
  for (int i = 0; i < n; i++) {
    auto t = clk::now();
    if (tfu_fill(fd, bo, 0, 256, 4096, i, sync[i])) { report("throttle", "FAIL", "submit failed at " + std::to_string(i)); break; }
    double ms = ms_since(t);
    if (blocked_at < 0 && ms > 20.0) {  // a drain of 128 x 4 MiB fills takes far longer than any scheduling hiccup
      blocked_at = i; blocked_ms = ms; pending_after = 0;
      for (int k = 0; k <= i; k++) if (drmSyncobjWait(fd, &sync[k], 1, 0, 0, nullptr)) pending_after++;
    }
  }
  drmSyncobjWait(fd, &sync[n - 1], 1, INT64_MAX, DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT, nullptr);
  for (auto s : sync) drmSyncobjDestroy(fd, s);
  bo_free(fd, bo);
  char d[160];
  if (blocked_at < 0) { report("throttle", "FAIL", "no submit blocked over 600 jobs (pre-r28 kernel has no throttle)"); return; }
  snprintf(d, sizeof d, "first blocking submit #%d (%.1f ms), %d jobs pending when it returned", blocked_at, blocked_ms, pending_after);
  report("throttle", (blocked_at == 256 && pending_after <= 129) ? "PASS" : "FAIL", d);
}
}  // namespace

int main(int argc, char **argv) {
  int fd = open_v3d();
  if (fd < 0) { fprintf(stderr, "no v3d render node\n"); return 2; }
  auto want = [&](const char *t) { if (argc < 2) return true; for (int i = 1; i < argc; i++) if (!strcmp(argv[i], t)) return true; return false; };
  if (want("tfu-ccol")) test_tfu_ccol(fd);
  if (want("priority")) test_priority(fd);
  if (want("throttle")) test_throttle(fd);
  close(fd);
  return failures ? 1 : 0;
}

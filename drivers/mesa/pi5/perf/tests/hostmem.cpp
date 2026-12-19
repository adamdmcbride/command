// hostmem: CPU read/write bandwidth of the memory V3DV can offer as HOST_VISIBLE (Pi 5, no GPU jobs).
//  1. a v3d BO (write-combined CPU mapping: what V3DV maps today, its only memory type)
//  2. a udmabuf over a memfd (cached CPU mapping), with DMA_BUF_IOCTL_SYNC around each CPU access
//     (the cache maintenance a HOST_CACHED, non-coherent memory type would do in vkInvalidate/FlushMappedMemoryRanges)
//  3. whether v3d imports that dma-buf (PRIME) and gives it a GPU address
// Reports GB/s for a sequential read (sum) and a write (memset) of SIZE MiB, median of REPS.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <linux/udmabuf.h>
#include <sys/syscall.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>
#include <xf86drm.h>
#include "v3d_drm.h"

static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

static double median(std::vector<double> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; }

struct Res { double rd, wr, sync_us; uint64_t sum; };

static Res bench(uint8_t *p, size_t n, int reps, int dmafd) {
  std::vector<double> rd, wr, sy; uint64_t total = 0;
  auto sync = [&](uint64_t flags) { if (dmafd >= 0) { dma_buf_sync s{flags}; ioctl(dmafd, DMA_BUF_IOCTL_SYNC, &s); } };
  for (int r = 0; r < reps; r++) {
    double t0 = now(); sync(DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE);
    memset(p, r + 1, n); sync(DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE); double t1 = now();
    wr.push_back(n / (t1 - t0) / 1e9);
    double s0 = now(); sync(DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ); double s1 = now();
    const uint64_t *q = (const uint64_t *)p; uint64_t a = 0, b = 0, c = 0, d = 0;
    for (size_t i = 0; i < n / 8; i += 4) { a += q[i]; b += q[i + 1]; c += q[i + 2]; d += q[i + 3]; }
    sync(DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ); double t2 = now();
    total += a + b + c + d; rd.push_back(n / (t2 - s0) / 1e9); sy.push_back((s1 - s0) * 1e6);
  }
  return {median(rd), median(wr), median(sy), total};
}

int main() {
  const size_t n = (size_t)(getenv("SIZE") ? atoi(getenv("SIZE")) : 64) << 20;
  const int reps = getenv("REPS") ? atoi(getenv("REPS")) : 7;
  int fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
  if (fd < 0) { perror("renderD128"); return 1; }
  drmVersionPtr v = drmGetVersion(fd); printf("drm=%s size_MiB=%zu reps=%d\n", v ? v->name : "?", n >> 20, reps);

  drm_v3d_create_bo cb{}; cb.size = n;
  if (drmIoctl(fd, DRM_IOCTL_V3D_CREATE_BO, &cb)) { perror("CREATE_BO"); return 1; }
  drm_v3d_mmap_bo mb{}; mb.handle = cb.handle;
  if (drmIoctl(fd, DRM_IOCTL_V3D_MMAP_BO, &mb)) { perror("MMAP_BO"); return 1; }
  auto *p = (uint8_t *)mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_SHARED, fd, mb.offset);
  if (p == MAP_FAILED) { perror("mmap bo"); return 1; }
  Res a = bench(p, n, reps, -1);
  printf("HOSTMEM v3d_bo_wc read_GBs=%.3f write_GBs=%.3f\n", a.rd, a.wr);
  munmap(p, n);

  int mfd = (int)syscall(SYS_memfd_create, "hostmem", MFD_ALLOW_SEALING | MFD_CLOEXEC);
  if (mfd < 0 || ftruncate(mfd, n) || fcntl(mfd, F_ADD_SEALS, F_SEAL_SHRINK)) { perror("memfd"); return 1; }
  int u = open("/dev/udmabuf", O_RDWR | O_CLOEXEC);
  if (u < 0) { perror("/dev/udmabuf"); return 1; }
  udmabuf_create uc{}; uc.memfd = mfd; uc.flags = UDMABUF_FLAGS_CLOEXEC; uc.offset = 0; uc.size = n;
  int dfd = ioctl(u, UDMABUF_CREATE, &uc);
  if (dfd < 0) { perror("UDMABUF_CREATE"); return 1; }
  auto *h = (uint8_t *)mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_SHARED, dfd, 0);
  if (h == MAP_FAILED) { perror("mmap udmabuf"); return 1; }
  Res b = bench(h, n, reps, dfd);
  printf("HOSTMEM udmabuf_cached_sync read_GBs=%.3f write_GBs=%.3f sync_start_read_us=%.0f\n", b.rd, b.wr, b.sync_us);
  Res c = bench(h, n, reps, -1);
  printf("HOSTMEM udmabuf_cached_nosync read_GBs=%.3f write_GBs=%.3f\n", c.rd, c.wr);
  std::vector<uint8_t> m(n); Res d = bench(m.data(), n, reps, -1);
  printf("HOSTMEM malloc read_GBs=%.3f write_GBs=%.3f\n", d.rd, d.wr);

  uint32_t handle = 0; int ir = drmPrimeFDToHandle(fd, dfd, &handle);
  drm_v3d_get_bo_offset go{}; go.handle = handle;
  int orr = ir ? -1 : drmIoctl(fd, DRM_IOCTL_V3D_GET_BO_OFFSET, &go);
  printf("HOSTMEM v3d_import rc=%d handle=%u offset_rc=%d gpu_offset=0x%x\n", ir, handle, orr, go.offset);
  printf("checksum=%llx\n", (unsigned long long)(a.sum ^ b.sum ^ c.sum ^ d.sum));
  return 0;
}

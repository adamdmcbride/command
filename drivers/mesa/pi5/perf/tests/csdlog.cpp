// csdlog: LD_PRELOAD shim. On the first DRM_IOCTL_V3D_SUBMIT_CSD it prints the supergroup packing the driver chose
// (CFG3: workgroups per supergroup, batches per supergroup, workgroup size; CFG4: batches) and exits the process
// before the job reaches the GPU. Lets the packing be checked for shaders that could hang the GPU.
// Only the FIRST CSD is printed: use a probe whose first launch is the kernel under test. With OpenCL (rusticl),
// clEnqueueFillBuffer/zero-fill of a buffer is itself a CSD and would be reported instead.
// Build: g++ -O2 -shared -fPIC csdlog.cpp -I<dir with v3d_drm.h> -I/usr/include/libdrm -o csdlog.so -ldl
#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <dlfcn.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <xf86drm.h>
#include "v3d_drm.h"
extern "C" int ioctl(int fd, unsigned long req, ...) {
  va_list ap; va_start(ap, req); void *arg = va_arg(ap, void *); va_end(ap);
  static auto real = (int (*)(int, unsigned long, void *))dlsym(RTLD_NEXT, "ioctl");
  if (req == DRM_IOCTL_V3D_SUBMIT_CSD) {
    auto *s = (drm_v3d_submit_csd *)arg; uint32_t c3 = s->cfg[3];
    printf("CSDLOG wgs_per_sg=%u batches_per_sg=%u wg_size=%u num_batches=%u threads=%u\n", (c3 >> 8) & 0xf, ((c3 >> 12) & 0xff) + 1,
           c3 & 0xff, s->cfg[4], (s->cfg[5] & 1) ? 4 : 2);
    printf("CSDLOG cfg3=0x%08x cfg4=%u cfg5=0x%08x\n", c3, s->cfg[4], s->cfg[5]); fflush(stdout); _exit(0);
  }
  return real(fd, req, arg);
}

// SPDX-License-Identifier: MIT
// Prints which modifiers an EGL driver offers for NV12 and P030 through EGL_EXT_image_dma_buf_import_modifiers
// (what a compositor such as kwin turns into its linux-dmabuf format table), on the GBM platform of a render
// node so it matches a compositor's EGL display. Use the default EGL vendor (system driver) or
// __EGL_VENDOR_LIBRARY_FILENAMES for a kit.
//   dmaq [/dev/dri/renderD128]
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <gbm.h>
#include <unistd.h>
#include <cstdio>
#include <vector>
int main(int argc, char **argv) {
  int fd = open(argc > 1 ? argv[1] : "/dev/dri/renderD128", O_RDWR | O_CLOEXEC); if (fd < 0) { perror("open"); return 2; }
  gbm_device *g = gbm_create_device(fd); if (!g) { fprintf(stderr, "gbm\n"); return 2; }
  EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, g, nullptr); EGLint ma, mi;
  if (!eglInitialize(d, &ma, &mi)) { fprintf(stderr, "eglInitialize\n"); return 2; }
  printf("DRIVER %s\n", ((const char *(*)(EGLDisplay))eglGetProcAddress("eglGetDisplayDriverName")) ?
         ((const char *(*)(EGLDisplay))eglGetProcAddress("eglGetDisplayDriverName"))(d) : "?");
  auto qf = (PFNEGLQUERYDMABUFFORMATSEXTPROC)eglGetProcAddress("eglQueryDmaBufFormatsEXT");
  auto qm = (PFNEGLQUERYDMABUFMODIFIERSEXTPROC)eglGetProcAddress("eglQueryDmaBufModifiersEXT");
  if (!qf || !qm) { printf("RESULT dmaq no_modifier_query\n"); return 1; }
  EGLint n = 0; qf(d, 0, nullptr, &n); std::vector<EGLint> f(n); qf(d, n, f.data(), &n);
  bool p030 = false, nv12 = false; for (EGLint x : f) { p030 |= x == DRM_FORMAT_P030; nv12 |= x == DRM_FORMAT_NV12; }
  printf("FORMATS count=%d nv12=%d p030=%d\n", n, nv12, p030);
  int sand_p030 = 0, sand_nv12 = 0;
  for (uint32_t fourcc : {DRM_FORMAT_NV12, DRM_FORMAT_P030}) {
    EGLint m = 0; qm(d, fourcc, 0, nullptr, nullptr, &m); std::vector<EGLuint64KHR> mods(m); std::vector<EGLBoolean> ext(m);
    if (m) qm(d, fourcc, m, mods.data(), ext.data(), &m);
    printf("MODIFIERS %.4s n=%d:", (const char *)&fourcc, m);
    for (int i = 0; i < m; i++) { printf(" 0x%016llx%s", (unsigned long long)mods[i], ext[i] ? "(ext)" : "");
      if (fourcc_mod_broadcom_mod(mods[i]) == DRM_FORMAT_MOD_BROADCOM_SAND128) (fourcc == DRM_FORMAT_P030 ? sand_p030 : sand_nv12)++; }
    printf("\n"); }
  printf("RESULT dmaq nv12_sand128=%d p030_sand128=%d\n", sand_nv12, sand_p030);
  eglTerminate(d); gbm_device_destroy(g); close(fd); return 0;
}

// Pi 5 standards lane: fd leak check for the v3d screen paths (fdfix.patch). 40 rounds each of
//   render: open renderD128 -> gbm_create_device -> EGL GBM display init (a second screen lookup on the same
//           file description, the cache-hit path that leaked one dup per round) -> terminate -> destroy -> close
//   kmsro:  the same on the vc4 KMS card node (kmsro opens v3d with ro->gpu_fd; destroy closed it twice)
// and counts this process's open fds before and after. GPU work: none beyond context-less display init.
// Prints FDLEAK <path> before=N after=M leaked=K and FDLEAK_RESULT fail=F.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <gbm.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#include <string>
static int nfds() { int n = 0; DIR *d = opendir("/proc/self/fd"); while (d && readdir(d)) n++; if (d) closedir(d); return n; }
static std::string kms_card() {
  for (int c = 0; c < 4; c++) {
    std::string p = "/dev/dri/card" + std::to_string(c); int fd = open(p.c_str(), O_RDWR | O_CLOEXEC); if (fd < 0) continue;
    gbm_device *g = gbm_create_device(fd); const char *b = g ? gbm_device_get_backend_name(g) : nullptr; bool ok = g != nullptr;
    if (g) gbm_device_destroy(g); close(fd); if (ok && b) return p;
  }
  return "";
}
static int round_trip(const std::string &path, int rounds) {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  for (int i = 0; i < 2; i++) { int fd = open(path.c_str(), O_RDWR | O_CLOEXEC); gbm_device *g = gbm_create_device(fd); if (g) gbm_device_destroy(g); close(fd); } // warm up
  int before = nfds();
  for (int i = 0; i < rounds; i++) {
    int fd = open(path.c_str(), O_RDWR | O_CLOEXEC); if (fd < 0) return -1;
    gbm_device *g = gbm_create_device(fd);
    if (g) {
      EGLDisplay d = gpd(EGL_PLATFORM_GBM_KHR, g, nullptr);
      if (d != EGL_NO_DISPLAY && eglInitialize(d, nullptr, nullptr)) eglTerminate(d);
      gbm_device_destroy(g);
    }
    close(fd);
  }
  eglReleaseThread();
  int after = nfds();
  printf("FDLEAK %s rounds=%d before=%d after=%d leaked=%d\n", path.c_str(), rounds, before, after, after - before);
  return after - before;
}
int main() {
  int fail = 0;
  int r = round_trip("/dev/dri/renderD128", 40); fail += r != 0;
  std::string card = kms_card();
  if (card.empty()) printf("FDLEAK kms card: none usable\n"); else { r = round_trip(card, 40); fail += r != 0; }
  printf("FDLEAK_RESULT fail=%d\n", fail);
  return fail ? 1 : 0;
}

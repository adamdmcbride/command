// cloexec: open the KMS node (vc4, card2) through GBM like a compositor does (kmsro renderonly path), then list
// every fd the process holds on a render node and whether FD_CLOEXEC is set. No GPU jobs.
#include <gbm.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
int main(int argc, char **argv) {
  int kms = open(argc > 1 ? argv[1] : "/dev/dri/card2", O_RDWR | O_CLOEXEC); if (kms < 0) { perror("open"); return 1; }
  gbm_device *g = gbm_create_device(kms); if (!g) { printf("CLOEXEC gbm_create_device failed\n"); return 1; }
  gbm_bo *bo = gbm_bo_create(g, 64, 64, GBM_FORMAT_XRGB8888, GBM_BO_USE_RENDERING | GBM_BO_USE_SCANOUT);
  printf("backend=%s bo=%s\n", gbm_device_get_backend_name(g), bo ? "ok" : "none");
  int bad = 0, n = 0; DIR *d = opendir("/proc/self/fd"); struct dirent *e;
  while ((e = readdir(d))) { int fd = atoi(e->d_name); char p[64], t[256] = {}; snprintf(p, sizeof p, "/proc/self/fd/%d", fd);
    if (readlink(p, t, sizeof t - 1) <= 0 || !strstr(t, "/dev/dri/")) continue;
    int fl = fcntl(fd, F_GETFD); n++; if (!(fl & FD_CLOEXEC)) bad++;
    printf("FD %d -> %s cloexec=%d\n", fd, t, !!(fl & FD_CLOEXEC)); }
  printf("CLOEXEC dri_fds=%d without_cloexec=%d %s\n", n, bad, bad ? "FAIL" : "PASS");
  if (bo) gbm_bo_destroy(bo); gbm_device_destroy(g); return bad != 0;
}

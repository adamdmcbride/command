// fbinfo: which framebuffers the display planes show right now (read-only KMS query, no master needed).
//   fbinfo [CARD] [SAMPLES] [MS]   one line per active plane per sample: plane, crtc, fb id, size, fourcc, modifier
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <ctime>
int main(int argc, char **argv) {
  int fd = open(argc > 1 ? argv[1] : "/dev/dri/card2", O_RDWR | O_CLOEXEC); if (fd < 0) { perror("open"); return 1; }
  drmSetClientCap(fd, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1);
  int n = argc > 2 ? atoi(argv[2]) : 1, ms = argc > 3 ? atoi(argv[3]) : 200;
  for (int s = 0; s < n; s++) {
    drmModePlaneRes *pr = drmModeGetPlaneResources(fd); if (!pr) { perror("planes"); return 1; }
    for (uint32_t i = 0; i < pr->count_planes; i++) { drmModePlane *p = drmModeGetPlane(fd, pr->planes[i]); if (!p) continue;
      if (p->fb_id) { drmModeFB2 *f = drmModeGetFB2(fd, p->fb_id);
        if (f) printf("FB s=%d plane=%u crtc=%u fb=%u %ux%u fourcc=%.4s mod=0x%016llx\n", s, p->plane_id, p->crtc_id, p->fb_id, f->width, f->height,
                      (const char *)&f->pixel_format, (unsigned long long)f->modifier);
        else printf("FB s=%d plane=%u crtc=%u fb=%u (getfb2 failed)\n", s, p->plane_id, p->crtc_id, p->fb_id);
        if (f) drmModeFreeFB2(f); }
      drmModeFreePlane(p); }
    drmModeFreePlaneResources(pr); fflush(stdout); usleep(ms * 1000);
  }
  return 0;
}

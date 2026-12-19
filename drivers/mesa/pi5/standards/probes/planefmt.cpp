// Pi 5 standards lane: read-only plane format check for direct YUV scanout (no DRM master, no commit).
// For every plane of every KMS card it prints the IN_FORMATS modifiers for NV12 and P030 and whether the base
// Broadcom SAND128 modifier is listed, plus whether a SAND128_COL_HEIGHT(h) buffer modifier would match it exactly
// (kwin's FormatModifierMap::containsFormat is an exact match without kwin/0007). Prints PLANEFMT lines and a summary.
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#include <cstdint>
#include <set>
#include <string>
int main() {
  int cards = 0, p030_planes = 0, nv12_planes = 0;
  for (int c = 0; c < 4; c++) {
    std::string path = "/dev/dri/card" + std::to_string(c);
    int fd = open(path.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) continue;
    drmSetClientCap(fd, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1);
    drmVersionPtr v = drmGetVersion(fd);
    drmModePlaneResPtr pr = drmModeGetPlaneResources(fd);
    if (!pr) { if (v) drmFreeVersion(v); close(fd); continue; }
    cards++;
    printf("CARD %s driver=%s planes=%u\n", path.c_str(), v ? v->name : "?", pr->count_planes);
    for (uint32_t i = 0; i < pr->count_planes; i++) {
      drmModeObjectPropertiesPtr props = drmModeObjectGetProperties(fd, pr->planes[i], DRM_MODE_OBJECT_PLANE);
      if (!props) continue;
      for (uint32_t k = 0; k < props->count_props; k++) {
        drmModePropertyPtr p = drmModeGetProperty(fd, props->props[k]);
        if (!p) continue;
        if (std::string(p->name) == "IN_FORMATS") {
          drmModePropertyBlobPtr blob = drmModeGetPropertyBlob(fd, (uint32_t)props->prop_values[k]);
          drmModeFormatModifierIterator it = {};
          std::set<uint64_t> nv12, p030;
          while (blob && drmModeFormatModifierBlobIterNext(blob, &it)) {
            if (it.fmt == DRM_FORMAT_NV12) nv12.insert(it.mod);
            if (it.fmt == DRM_FORMAT_P030) p030.insert(it.mod);
          }
          auto show = [&](const char *n, const std::set<uint64_t> &m) {
            if (m.empty()) return;
            const uint64_t colh = DRM_FORMAT_MOD_BROADCOM_SAND128_COL_HEIGHT(2176);
            printf("PLANEFMT plane=%u %s mods=", pr->planes[i], n);
            for (uint64_t x : m) printf("0x%016llx,", (unsigned long long)x);
            printf(" sand128_base=%d col_height_exact=%d\n", m.count(DRM_FORMAT_MOD_BROADCOM_SAND128) ? 1 : 0, m.count(colh) ? 1 : 0);
          };
          show("NV12", nv12); show("P030", p030);
          nv12_planes += !nv12.empty(); p030_planes += !p030.empty();
          if (blob) drmModeFreePropertyBlob(blob);
        }
        drmModeFreeProperty(p);
      }
      drmModeFreeObjectProperties(props);
    }
    drmModeFreePlaneResources(pr); if (v) drmFreeVersion(v); close(fd);
  }
  printf("PLANEFMT_SUMMARY cards=%d planes_with_nv12=%d planes_with_p030=%d\n", cards, nv12_planes, p030_planes);
  return 0;
}

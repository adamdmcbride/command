/* i915caps: read-only i915 GETPARAM / context GETPARAM queries on the render node.
 * No batches are submitted. Intel GL lane, Command OS MacBookPro11,1 (Haswell GT3). */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <drm/i915_drm.h>

static int gp(int fd, int p, int *v) {
  struct drm_i915_getparam g = {.param = p, .value = v};
  return ioctl(fd, DRM_IOCTL_I915_GETPARAM, &g);
}

int main(int argc, char **argv) {
  const char *node = argc > 1 ? argv[1] : "/dev/dri/renderD128";
  int fd = open(node, O_RDWR | O_CLOEXEC);
  if (fd < 0) { perror(node); return 1; }
  static const struct { int p; const char *n; } ps[] = {
    {I915_PARAM_CHIPSET_ID, "CHIPSET_ID"}, {I915_PARAM_REVISION, "REVISION"},
    {I915_PARAM_HAS_ALIASING_PPGTT, "HAS_ALIASING_PPGTT(0none,1alias,2full,3full48)"},
    {I915_PARAM_HAS_EXEC_SOFTPIN, "HAS_EXEC_SOFTPIN"},
    {I915_PARAM_HAS_EXEC_NO_RELOC, "HAS_EXEC_NO_RELOC"},
    {I915_PARAM_HAS_EXEC_HANDLE_LUT, "HAS_EXEC_HANDLE_LUT"},
    {I915_PARAM_HAS_EXEC_FENCE_ARRAY, "HAS_EXEC_FENCE_ARRAY"},
    {I915_PARAM_HAS_EXEC_TIMELINE_FENCES, "HAS_EXEC_TIMELINE_FENCES"},
    {I915_PARAM_HAS_EXEC_CAPTURE, "HAS_EXEC_CAPTURE"},
    {I915_PARAM_HAS_EXEC_ASYNC, "HAS_EXEC_ASYNC"},
    {I915_PARAM_HAS_BSD, "HAS_BSD(video ring)"}, {I915_PARAM_HAS_VEBOX, "HAS_VEBOX"},
    {I915_PARAM_HAS_BLT, "HAS_BLT"}, {I915_PARAM_HAS_LLC, "HAS_LLC"},
    {I915_PARAM_HAS_WT, "HAS_WT"}, {I915_PARAM_HAS_USERPTR_PROBE, "HAS_USERPTR_PROBE"},
    {I915_PARAM_MMAP_VERSION, "MMAP_VERSION"}, {I915_PARAM_MMAP_GTT_VERSION, "MMAP_GTT_VERSION"},
    {I915_PARAM_CMD_PARSER_VERSION, "CMD_PARSER_VERSION"},
    {I915_PARAM_HAS_SCHEDULER, "HAS_SCHEDULER"}, {I915_PARAM_HAS_CONTEXT_ISOLATION, "HAS_CONTEXT_ISOLATION"},
    {I915_PARAM_CS_TIMESTAMP_FREQUENCY, "CS_TIMESTAMP_FREQUENCY"},
    {I915_PARAM_EU_TOTAL, "EU_TOTAL"}, {I915_PARAM_SUBSLICE_TOTAL, "SUBSLICE_TOTAL"},
    {I915_PARAM_HAS_GPU_RESET, "HAS_GPU_RESET"}, {I915_PARAM_HAS_RESOURCE_STREAMER, "HAS_RESOURCE_STREAMER"},
  };
  for (unsigned i = 0; i < sizeof ps / sizeof ps[0]; i++) {
    int v = 0;
    if (gp(fd, ps[i].p, &v)) printf("%-48s err\n", ps[i].n);
    else printf("%-48s %d (0x%x)\n", ps[i].n, v, v);
  }
  struct drm_i915_gem_context_param cp = {.ctx_id = 0, .param = I915_CONTEXT_PARAM_GTT_SIZE};
  if (ioctl(fd, DRM_IOCTL_I915_GEM_CONTEXT_GETPARAM, &cp) == 0)
    printf("%-48s %llu (2^%d)\n", "CONTEXT_GTT_SIZE", (unsigned long long)cp.value, __builtin_ctzll(cp.value));
  else perror("CONTEXT_GTT_SIZE");
  struct drm_i915_gem_get_aperture ap = {0};
  if (ioctl(fd, DRM_IOCTL_I915_GEM_GET_APERTURE, &ap) == 0)
    printf("%-48s %llu MiB (avail %llu MiB)\n", "APERTURE", (unsigned long long)ap.aper_size >> 20,
           (unsigned long long)ap.aper_available_size >> 20);
  close(fd);
  return 0;
}

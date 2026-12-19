/* VK_KHR_shader_clock and VK_KHR_compute_shader_derivatives checks:
 * clock reads increase (subgroup and device scope, high word 0); dFdx/dFdy
 * in compute with quad and linear derivative groups.
 *   cs2 ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR df = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR };
   VkPhysicalDeviceShaderClockFeaturesKHR cf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_CLOCK_FEATURES_KHR, .pNext = &df };
   const char *ext[] = { "VK_KHR_shader_clock", "VK_KHR_compute_shader_derivatives" };
   vkt_init(&t, argc, argv, &cf, ext, 2);
   int checks = 0;
   checks++;
   VKT_CHECK(cf.shaderSubgroupClock && cf.shaderDeviceClock, "clock %d %d", cf.shaderSubgroupClock, cf.shaderDeviceClock);
   checks++;
   VKT_CHECK(df.computeDerivativeGroupQuads && df.computeDerivativeGroupLinear, "derivatives %d %d",
             df.computeDerivativeGroupQuads, df.computeDerivativeGroupLinear);

   struct vkt_buf cb = vkt_buffer(&t, 64 * 4 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf qb = vkt_buffer(&t, 64 * 4 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf lb = vkt_buffer(&t, 64 * 2 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_compute cc = vkt_compute(&t, "clock.comp", &cb, 1);
   struct vkt_compute qc = vkt_compute(&t, "derivq.comp", &qb, 1);
   struct vkt_compute lc = vkt_compute(&t, "derivl.comp", &lb, 1);
   checks++;
   vkt_dispatch(&t, &cc, 4, NULL, 0);
   vkt_dispatch(&t, &qc, 2, NULL, 0);
   vkt_dispatch(&t, &lc, 4, NULL, 0);
   checks++;

   if (t.gpu) {
      const uint32_t *c = cb.map;
      for (uint32_t i = 0; i < 64; i++) {
         checks++;
         VKT_CHECK(c[i * 4] == 1 && c[i * 4 + 1] == 1 && c[i * 4 + 2] == 1 && c[i * 4 + 3] == 0,
                   "clock inv %u: %u %u %u %u", i, c[i * 4], c[i * 4 + 1], c[i * 4 + 2], c[i * 4 + 3]);
      }
      const float *q = qb.map;
      for (uint32_t i = 0; i < 64; i++) {
         uint32_t x = i % 8, y = (i / 8) % 4;
         float e[4] = { 3, 5, 2 * (x & ~1u) + 1, 2 * (y & ~1u) + 1 };
         checks++;
         VKT_CHECK(!memcmp(&q[i * 4], e, 16), "quads inv %u (%u,%u): %g %g %g %g expected %g %g %g %g", i, x, y,
                   q[i * 4], q[i * 4 + 1], q[i * 4 + 2], q[i * 4 + 3], e[0], e[1], e[2], e[3]);
      }
      const float *l = lb.map;
      for (uint32_t i = 0; i < 64; i++) {
         checks++;
         VKT_CHECK(l[i * 2] == 1 && l[i * 2 + 1] == 2, "linear inv %u: %g %g", i, l[i * 2], l[i * 2 + 1]);
      }
   }
   return vkt_done(&t, "cs2", checks);
}

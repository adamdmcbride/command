/* A 32-bit mix() (flrp) in a compute shader with double and int64 ALU must
 * compile and run: f[i] = mix(f[i], f[i + 8], f[(i + 3) & 15]).
 *   flrp64 ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#include <math.h>

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   struct vkt_buf b = vkt_buffer(&t, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   float *f = b.map;
   float in[16];
   for (int i = 0; i < 16; i++)
      f[i] = in[i] = i < 8 ? (float)i : 0.125f * (float)(i - 8) + 0.0625f;
   double *d = (double *)((char *)b.map + 64); d[0] = 3.0; d[1] = 0.25;
   uint64_t *u = (uint64_t *)((char *)b.map + 80); u[0] = 1ull << 33; u[1] = 5;
   struct vkt_compute cp = vkt_compute(&t, "flrp64.comp", &b, 1);
   checks++; /* pipeline created: the shader compiled */
   VkCommandBuffer cb = vkt_begin(&t);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp.p);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp.l, 0, 1, &cp.s, 0, NULL);
   t.vkCmdDispatch(cb, 1, 1, 1);
   if (!t.gpu) {
      VKR(t.vkEndCommandBuffer(cb));
      printf("RECORDED flrp64 (no GPU: values not checked)\n");
      return vkt_done(&t, "flrp64", checks);
   }
   vkt_submit(&t, cb);
   for (int i = 0; i < 8; i++) {
      float x = in[i], y = in[i + 8], a = in[(i + 3) & 15];
      float e = x * (1.0f - a) + y * a;
      checks++;
      VKT_CHECK(fabsf(f[i] - e) <= 1e-5f * (1.0f + fabsf(e)), "f[%d] = %g expected %g", i, f[i], e);
   }
   checks += 2;
   VKT_CHECK(d[0] == 3.0 * 0.25 + 0.5, "d[0] = %g", d[0]);
   VKT_CHECK(u[0] == (1ull << 33) * 5 + 3, "u[0] = %llu", (unsigned long long)u[0]);
   return vkt_done(&t, "flrp64", checks);
}

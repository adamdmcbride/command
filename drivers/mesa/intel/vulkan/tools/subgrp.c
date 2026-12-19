/* Batch 1: subgroup CLUSTERED (add/max/xor, cluster 2/4/8) and KHR_shader_quad_control
 * quad votes, checked against a host model built from the reported subgroup ids.
 *   subgrp ICD SPV_DIR    (VKT_GPU=1 dispatches and checks) */
#include "vkt.h"
int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceShaderQuadControlFeaturesKHR qc = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_QUAD_CONTROL_FEATURES_KHR, .shaderQuadControl = VK_TRUE };
   VkPhysicalDeviceShaderMaximalReconvergenceFeaturesKHR mr = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_MAXIMAL_RECONVERGENCE_FEATURES_KHR, .pNext = &qc, .shaderMaximalReconvergence = VK_TRUE };
   const char *ext[] = { "VK_KHR_shader_quad_control", "VK_KHR_shader_maximal_reconvergence" };
   vkt_init(&t, argc, argv, &mr, ext, 2);
   enum { G = 4, N = G * 64 };
   struct vkt_buf b = vkt_buffer(&t, N * 8 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(b.map, 0xff, N * 8 * 4);
   struct vkt_compute c = vkt_compute(&t, "subgrp.comp", &b, 1);
   int checks = 1;
   vkt_dispatch(&t, &c, G, NULL, 0);
   if (t.gpu) {
      uint32_t *o = b.map;
      /* index rows by (workgroup, subgroup id, invocation) */
      for (int i = 0; i < N; i++) {
         uint32_t *r = o + i * 8, sid = r[0], wg = i / 64;
         uint32_t inv = sid % 64, sg = sid / 64;
         uint32_t add4 = 0, max8 = 0, xor2 = 0, all = 1, any = 0;
         for (int j = wg * 64; j < wg * 64 + 64; j++) {
            uint32_t *q = o + j * 8;
            if (q[0] / 64 != sg) continue;
            uint32_t qi = q[0] % 64, v = q[1];
            if (qi / 4 == inv / 4) { add4 += v; all &= v % 5 != 0; any |= v % 5 == 0; }
            if (qi / 8 == inv / 8 && v > max8) max8 = v;
            if (qi / 2 == inv / 2) xor2 ^= v;
         }
         checks += 5;
         VKT_CHECK(r[2] == add4, "clustered add 4 inv %d: %u want %u", i, r[2], add4);
         VKT_CHECK(r[3] == max8, "clustered max 8 inv %d: %u want %u", i, r[3], max8);
         VKT_CHECK(r[4] == xor2, "clustered xor 2 inv %d: %u want %u", i, r[4], xor2);
         VKT_CHECK(r[5] == all, "quad all inv %d: %u want %u", i, r[5], all);
         VKT_CHECK(r[6] == any, "quad any inv %d: %u want %u", i, r[6], any);
      }
      printf("subgroup size %u\n", o[7]);
   }
   return vkt_done(&t, "subgrp", checks);
}

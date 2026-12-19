/* VK_KHR_cooperative_matrix (emulated on Haswell with vector ALU + subgroup ops): 16x16x16
 * D = A*B + C in fp32 (row/column major loads, element-wise ops), fp16 x fp16 + fp32, and
 * uint8 x uint8 + uint32, NT tiles per dispatch, checked against the CPU.
 *   cmat ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#include <math.h>
#define NT 512
static uint16_t f2h(float f)
{
   uint32_t u; memcpy(&u, &f, 4);
   if ((u & 0x7fffffff) == 0) return (uint16_t)(u >> 16);
   int e = (int)((u >> 23) & 0xff) - 127 + 15;
   return (uint16_t)(((u >> 16) & 0x8000) | ((uint32_t)e << 10) | ((u >> 13) & 0x3ff));
}
static float h2f(uint16_t h)
{
   uint32_t e = (h >> 10) & 0x1f, m = h & 0x3ff; float v = e ? ldexpf((float)(m | 0x400), (int)e - 25) : ldexpf((float)m, -24);
   return h & 0x8000 ? -v : v;
}
int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceCooperativeMatrixFeaturesKHR cf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR };
   const char *ext[] = { "VK_KHR_cooperative_matrix" };
   vkt_init(&t, argc, argv, &cf, ext, 1);
   int checks = 1;
   PFN_vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR gp =
      (PFN_vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR)t.gipa(t.inst, "vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR");
   uint32_t np = 0; if (gp) gp(t.pd, &np, NULL);
   printf("cooperativeMatrix %u, %u property entries\n", cf.cooperativeMatrix, np);
   VKT_CHECK(cf.cooperativeMatrix && np >= 5, "cooperative matrix not reported");
   const size_t n = (size_t)NT * 256;
   /* fp32 test */
   struct vkt_buf ba = vkt_buffer(&t, n * 4 * 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf bb = vkt_buffer(&t, n * 4 * 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf bc = vkt_buffer(&t, n * 4 * 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf bd = vkt_buffer(&t, n * 4 * 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   float *A = ba.map, *B = bb.map, *C = bc.map, *D = bd.map;
   for (size_t i = 0; i < n; i++) {
      A[i] = (float)((int)((i * 7) % 17) - 8) * 0.25f;
      B[i] = (float)((int)((i * 5) % 13) - 6) * 0.5f;
      C[i] = (float)((int)((i * 3) % 11) - 5);
      D[i] = -12345;
   }
   struct vkt_buf bufs[4] = { ba, bb, bc, bd };
   struct vkt_compute c = vkt_compute(&t, "cmat.comp", bufs, 4);
   vkt_dispatch(&t, &c, NT, NULL, 0);
   if (t.gpu) {
      int bad = 0;
      for (size_t tile = 0; tile < NT; tile++) {
         const float *a = A + tile * 256, *b = B + tile * 256, *cc = C + tile * 256, *d = D + tile * 256;
         for (int r = 0; r < 16; r++)
            for (int col = 0; col < 16; col++) {
               double e = cc[col * 16 + r];   /* C loaded column-major */
               for (int k = 0; k < 16; k++) e += (double)a[r * 16 + k] * b[k * 16 + col];
               e = e * 2 - 1;
               checks++;
               if (fabs(d[r * 16 + col] - e) > 1e-3 * (1 + fabs(e))) {
                  if (bad++ < 5) VKT_CHECK(0, "fp32 tile %zu [%d][%d]: %g want %g", tile, r, col, d[r * 16 + col], e);
                  else vkt_fail++;
               }
            }
      }
   }
   /* fp16 / uint8 test */
   uint16_t *H = ba.map; uint8_t *U = bb.map; float *F = bc.map; uint32_t *UD = bd.map;
   for (size_t i = 0; i < 2 * n; i++) {
      H[i] = f2h((float)((int)((i * 7) % 9) - 4) * 0.125f);
      U[i] = (uint8_t)((i * 11) % 23);
      F[i] = (float)((int)((i * 3) % 7) - 3);
      UD[i] = 0xdeadbeef;
   }
   struct vkt_compute c2 = vkt_compute(&t, "cmath.comp", bufs, 4);
   vkt_dispatch(&t, &c2, NT, NULL, 0);
   if (t.gpu) {
      int bad = 0;
      for (size_t tile = 0; tile < NT; tile++) {
         const uint16_t *ha = H + tile * 256, *hb = H + tile * 256 + 512 * 16;
         const float *fc = F + tile * 256; const float *fo = F + tile * 256 + n;
         const uint8_t *ua = U + tile * 256, *ub = U + tile * 256 + 512 * 16;
         const uint32_t *ud = UD + tile * 256;
         for (int r = 0; r < 16; r++)
            for (int col = 0; col < 16; col++) {
               double e = fc[r * 16 + col];
               for (int k = 0; k < 16; k++) e += (double)h2f(ha[r * 16 + k]) * h2f(hb[k * 16 + col]);
               checks++;
               if (fabs(fo[r * 16 + col] - e) > 1e-2 * (1 + fabs(e))) {
                  if (bad++ < 5) VKT_CHECK(0, "fp16 tile %zu [%d][%d]: %g want %g", tile, r, col, fo[r * 16 + col], e);
                  else vkt_fail++;
               }
               uint32_t ue = 7;
               for (int k = 0; k < 16; k++) ue += (uint32_t)ua[r * 16 + k] * ub[col * 16 + k];  /* B column-major */
               checks++;
               if (ud[r * 16 + col] != ue) {
                  if (bad++ < 10) VKT_CHECK(0, "u8 tile %zu [%d][%d]: %u want %u", tile, r, col, ud[r * 16 + col], ue);
                  else vkt_fail++;
               }
            }
      }
   }
   return vkt_done(&t, "cmat", checks);
}

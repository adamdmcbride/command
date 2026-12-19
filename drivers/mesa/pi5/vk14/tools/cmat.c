/* VK_KHR_cooperative_matrix: the advertised 16x16x16 configurations.
 * D = A*B + C (A row-major, B column-major), E = 2*D stored column-major,
 * checked against a CPU reference. Also the properties list.
 *   cmat ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#include <math.h>

static uint16_t f2h(float f)
{
   uint32_t x; memcpy(&x, &f, 4);
   uint32_t s = (x >> 16) & 0x8000, e = (x >> 23) & 0xff, m = x & 0x7fffff;
   if (e == 0) return s;
   int ne = (int)e - 127 + 15;
   if (ne <= 0) return s;
   if (ne >= 31) return s | 0x7c00;
   uint32_t h = s | (ne << 10) | (m >> 13);
   if ((m >> 12) & 1) h++; /* round half up: inputs are small integers/halves, exact */
   return h;
}
static float h2f(uint16_t h)
{
   uint32_t s = (h & 0x8000) << 16, e = (h >> 10) & 0x1f, m = h & 0x3ff, x;
   if (e == 0) x = s; else x = s | ((e - 15 + 127) << 23) | (m << 13);
   float f; memcpy(&f, &x, 4); return f;
}

enum kind { F32, F16, H16, S8 };
static const char *names[] = { "cmat_f32.comp", "cmat_f16.comp", "cmat_h16.comp", "cmat_s8.comp" };

static int run(struct vkt *t, enum kind k)
{
   int checks = 0;
   const size_t ab = k == F32 ? 4 : k == S8 ? 1 : 2, cd = k == H16 ? 2 : 4;
   struct vkt_buf b[5];
   b[0] = vkt_buffer(t, 256 * ab, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   b[1] = vkt_buffer(t, 256 * ab, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   b[2] = vkt_buffer(t, 256 * cd, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   b[3] = vkt_buffer(t, 256 * cd, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   b[4] = vkt_buffer(t, 256 * 4 + 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   /* small integer values: every result is exact in each type */
   double A[16][16], B[16][16], C[16][16];
   for (int r = 0; r < 16; r++)
      for (int c = 0; c < 16; c++) {
         A[r][c] = ((r * 3 + c * 5) % 7) - 3;
         B[r][c] = ((r * 2 + c * 7) % 5) - 2;
         C[r][c] = ((r + c) % 9) - 4;
      }
   for (int r = 0; r < 16; r++)
      for (int c = 0; c < 16; c++) {
         int ai = r * 16 + c, bi = c * 16 + r; /* B column-major */
         if (k == F32) { ((float *)b[0].map)[ai] = A[r][c]; ((float *)b[1].map)[bi] = B[r][c]; }
         else if (k == S8) { ((int8_t *)b[0].map)[ai] = A[r][c]; ((int8_t *)b[1].map)[bi] = B[r][c]; }
         else { ((uint16_t *)b[0].map)[ai] = f2h(A[r][c]); ((uint16_t *)b[1].map)[bi] = f2h(B[r][c]); }
         if (k == H16) ((uint16_t *)b[2].map)[ai] = f2h(C[r][c]);
         else if (k == S8) ((int32_t *)b[2].map)[ai] = C[r][c];
         else ((float *)b[2].map)[ai] = C[r][c];
      }
   memset(b[3].map, 0xcc, 256 * cd);
   memset(b[4].map, 0xcc, 256 * 4 + 16);
   struct vkt_compute c = vkt_compute(t, names[k], b, 5);
   vkt_dispatch(t, &c, 1, NULL, 0);
   checks++;
   if (!t->gpu) return checks;
   for (int r = 0; r < 16; r++)
      for (int col = 0; col < 16; col++) {
         double want = C[r][col];
         for (int i = 0; i < 16; i++) want += A[r][i] * B[i][col];
         double got, got2;
         int di = r * 16 + col, ei = col * 16 + r; /* E column-major */
         if (k == H16) { got = h2f(((uint16_t *)b[3].map)[di]); got2 = h2f(((uint16_t *)b[4].map)[ei]); }
         else if (k == S8) { got = ((int32_t *)b[3].map)[di]; got2 = ((int32_t *)b[4].map)[ei]; }
         else { got = ((float *)b[3].map)[di]; got2 = ((float *)b[4].map)[ei]; }
         checks += 2;
         VKT_CHECK(got == want, "%s D[%d][%d] got %g want %g", names[k], r, col, got, want);
         VKT_CHECK(got2 == 2 * want, "%s E[%d][%d] got %g want %g", names[k], r, col, got2, 2 * want);
      }
   const uint32_t len = *(uint32_t *)((char *)b[4].map + 256 * cd);
   checks++;
   VKT_CHECK(len == 16, "%s length() %u", names[k], len);
   return checks;
}

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceCooperativeMatrixFeaturesKHR cf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR };
   const char *ext[] = { "VK_KHR_cooperative_matrix" };
   vkt_init(&t, argc, argv, &cf, ext, 1);
   int checks = 1;
   VKT_CHECK(cf.cooperativeMatrix, "cooperativeMatrix feature");

   PFN_vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR gp =
      (PFN_vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR)t.gipa(t.inst, "vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR");
   uint32_t n = 0;
   VKR(gp(t.pd, &n, NULL));
   VkCooperativeMatrixPropertiesKHR p[16];
   for (uint32_t i = 0; i < 16; i++) p[i] = (VkCooperativeMatrixPropertiesKHR){ .sType = VK_STRUCTURE_TYPE_COOPERATIVE_MATRIX_PROPERTIES_KHR };
   if (n > 16) n = 16;
   VKR(gp(t.pd, &n, p));
   checks++;
   VKT_CHECK(n >= 4, "properties %u", n);
   for (uint32_t i = 0; i < n; i++)
      printf("cmat %ux%ux%u A%d B%d C%d R%d sat %d scope %d\n", p[i].MSize, p[i].NSize, p[i].KSize, p[i].AType, p[i].BType,
             p[i].CType, p[i].ResultType, p[i].saturatingAccumulation, p[i].scope);
   for (int k = F32; k <= S8; k++)
      checks += run(&t, k);
   return vkt_done(&t, "cmat", checks);
}

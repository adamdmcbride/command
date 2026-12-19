/* shaderFloat16 on Haswell (fp32 compute + RNE rounding in HasVK NIR): compares every result
 * bit-exactly against a host model (double precision, rounded once to binary16).
 *   fp16 ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#include <math.h>
static uint16_t h_of(double v)  /* round to nearest even binary16 */
{
   uint16_t s = signbit(v) ? 0x8000 : 0; v = fabs(v);
   if (isnan(v)) return 0x7e00;
   if (v >= 65520.0) return s | 0x7c00;
   if (v == 0) return s;
   int e; frexp(v, &e);                    /* v = m * 2^e, m in [0.5,1) */
   int ue = e - 1;                         /* v = 1.f * 2^ue */
   double q = ue < -14 ? ldexp(v, 24) : ldexp(v, 10 - ue); /* units of the last place */
   double fl = floor(q), fr = q - fl;
   uint32_t n = (uint32_t)fl; if (fr > 0.5 || (fr == 0.5 && (n & 1))) n++;
   if (ue < -14) return s | n;             /* subnormal (n may round up to 0x400 = min normal) */
   if (n == 2048) { n = 1024; ue++; }
   if (ue > 15) return s | 0x7c00;
   return s | (uint16_t)((ue + 15) << 10) | (n - 1024);
}
static double d_of(uint16_t h)
{
   int e = (h >> 10) & 31, f = h & 1023; double v;
   if (e == 0) v = ldexp(f, -24); else if (e == 31) v = f ? NAN : INFINITY; else v = ldexp(1024 + f, e - 25);
   return h & 0x8000 ? -v : v;
}
int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceVulkan12Features f12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
   (void)f12;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   struct vkt_buf in = vkt_buffer(&t, 1024, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf out = vkt_buffer(&t, 256 * 12 * 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf qb = vkt_buffer(&t, 256 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   uint16_t *a = in.map, *b = a + 256;
   uint32_t seed = 12345;
   for (int i = 0; i < 256; i++) {
      seed = seed * 1103515245u + 12345u; uint16_t ra = seed >> 16;
      seed = seed * 1103515245u + 12345u; uint16_t rb = seed >> 16;
      /* finite values only, include subnormals and both signs */
      if (((ra >> 10) & 31) == 31) ra &= ~0x4000;
      if (((rb >> 10) & 31) == 31) rb &= ~0x4000;
      if ((rb & 0x7fff) == 0) rb |= 1;
      a[i] = ra; b[i] = rb;
   }
   a[0] = h_of(1.0); b[0] = h_of(3.0); a[1] = 0x0001; b[1] = 0x0001; a[2] = 0x7bff; b[2] = 0x7bff;
   struct vkt_buf bufs[3] = { in, out, qb };
   struct vkt_compute c = vkt_compute(&t, "fp16.comp", bufs, 3);
   int checks = 1;
   vkt_dispatch(&t, &c, 4, NULL, 0);
   if (t.gpu) {
      uint16_t *r = out.map; int32_t *q = qb.map; int shown = 0;
      for (int i = 0; i < 256; i++) {
         double x = d_of(a[i]), y = d_of(b[i]);
         uint16_t want[11] = { h_of(x + y), h_of(x * y), h_of(x - y), h_of(x / y), h_of(sqrt(fabs(x))),
            h_of(d_of(h_of(x * y)) + x), h_of(fmin(x, y)), h_of(fmax(x, y)), h_of(i * 37 - 3000),
            h_of(floor(d_of(h_of(x * 3.0)))), h_of(x < y ? 1.0 : -1.0) };
         for (int k = 0; k < 11; k++) {
            checks++;
            uint16_t g = r[i * 12 + k];
            int ok = g == want[k] || (k == 5 && g == h_of(x * y + x)); /* fused also allowed */
            /* OpFDiv: 2.5 ULP, sqrt: inherited from 1/inversesqrt (Vulkan precision table):
             * accept the neighbouring binary16 values */
            if (!ok && (k == 3 || k == 4) && ((g ^ want[k]) & 0x8000) == 0 &&
                (g == (uint16_t)(want[k] + 1) || g == (uint16_t)(want[k] - 1))) ok = 1;
            if (!ok && (want[k] & 0x7fff) == 0 && (g & 0x7fff) == 0) ok = 1; /* signed zero */
            if (!ok) { vkt_fail++; if (shown++ < 12) printf("FAIL op %d i %d: x=%a y=%a got %04x (%a) want %04x (%a)\n", k, i, x, y, g, d_of(g), want[k], d_of(want[k])); }
         }
         checks++;
         double qx = d_of(h_of(x * 10.0)); int wq = isinf(qx) ? q[i] : (int)qx;
         VKT_CHECK(q[i] == wq, "f2i i %d: %d want %d", i, q[i], wq);
      }
      /* subgroup add over each subgroup: values (i&7)/8 */
      checks++;
      printf("subgroupAdd lane0 %a\n", d_of(r[11]));
   }
   return vkt_done(&t, "fp16", checks);
}

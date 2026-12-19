/* Regression probe for the gfx7 elk HF fallback: fp16 compares and conversions that NIR
 * narrows to 16-bit sources (elk-gfx7-hf-fallback.patch), checked exactly on the host.
 *   fp16n ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#include <math.h>
static uint16_t h_of(double v)  /* round to nearest even binary16 */
{
   uint16_t s = signbit(v) ? 0x8000 : 0; v = fabs(v);
   if (isnan(v)) return 0x7e00;
   if (v >= 65520.0) return s | 0x7c00;
   if (v == 0) return s;
   int e; frexp(v, &e);
   int ue = e - 1;
   double q = ue < -14 ? ldexp(v, 24) : ldexp(v, 10 - ue);
   double fl = floor(q), fr = q - fl;
   uint32_t n = (uint32_t)fl; if (fr > 0.5 || (fr == 0.5 && (n & 1))) n++;
   if (ue < -14) return s | n;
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
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   struct vkt_buf in = vkt_buffer(&t, 1024, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf out = vkt_buffer(&t, 256 * 10 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   uint16_t *a = in.map, *b = a + 256;
   uint32_t seed = 777;
   for (int i = 0; i < 256; i++) {
      seed = seed * 1103515245u + 12345u; uint16_t ra = seed >> 16;
      seed = seed * 1103515245u + 12345u; uint16_t rb = seed >> 16;
      if (((ra >> 10) & 31) == 31) ra &= ~0x4000;
      if (((rb >> 10) & 31) == 31) rb &= ~0x4000;
      a[i] = ra; b[i] = (i & 7) == 0 ? ra : rb;      /* every 8th pair equal */
   }
   a[1] = 0x8000; b[1] = 0x0000;                      /* -0 vs +0 */
   a[2] = 0x0001; b[2] = 0x8001;                      /* subnormals */
   struct vkt_buf bufs[2] = { in, out };
   struct vkt_compute c = vkt_compute(&t, "fp16n.comp", bufs, 2);
   int checks = 1;
   vkt_dispatch(&t, &c, 4, NULL, 0);
   if (t.gpu) {
      int32_t *q = out.map;
      for (int i = 0; i < 256; i++) {
         double x = d_of(a[i]), y = d_of(b[i]);
         float fx = (float)x;
         double p = d_of(h_of(x * y));
         int32_t want[10];
         want[0] = (x < y) | (x >= y) << 1 | (x == y) << 2 | (x != y) << 3;
         want[1] = (int)x;
         want[2] = (int)(uint32_t)fabs(x);
         want[3] = isinf(p) ? q[i * 10 + 3] : (int)p;   /* inf -> int is undefined */
         memcpy(&want[4], &fx, 4);
         want[5] = x > 0 ? 1 : x < 0 ? -1 : 0;
         want[6] = (x < 0.5) | (fabs(x) > y) << 1 | (-x < y) << 2 | (x >= y) << 3;
         want[7] = (int)fmin(fmax(x, -1000.0), 1000.0);
         want[8] = (int16_t)(x < y ? a[i] : b[i]);
         want[9] = (int16_t)h_of((double)(float)((float)x * 0.25f + (float)y));
         for (int k = 0; k < 10; k++) {
            checks++;
            int32_t g = q[i * 10 + k], w = want[k];
            int ok = g == w;
            if (!ok && k == 9 && (g == (int16_t)h_of(x * 0.25 + y))) ok = 1; /* fused fma allowed */
            if (!ok && k == 8 && x == y && ((g ^ w) & 0x7fff) == 0) ok = 1; /* +-0 pick */
            VKT_CHECK(ok, "op %d i %d x=%a y=%a got %d (0x%x) want %d (0x%x)", k, i, x, y, g, g, w, w);
         }
      }
   }
   return vkt_done(&t, "fp16n", checks);
}

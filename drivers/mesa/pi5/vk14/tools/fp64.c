/* shaderFloat64 / shaderInt64 check: fp64.comp against the CPU.
 *   fp64 ICD SPV_DIR    (VKT_GPU=1 checks 64 x 32 results)
 */
#include "vkt.h"
#include <math.h>
#include <stdint.h>
#define N 64
static uint64_t rng = 0x9e3779b97f4a7c15ull;
static uint64_t next(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }
static double rnd_double(int i)
{
   static const double special[] = { 0.0, -0.0, 1.0, -1.0, 0.5, 3.0, 1e300, -1e-300, 2.5, 7.0, 1e-310, 123456789.125 };
   if (i < (int)(sizeof(special) / sizeof(special[0]))) return special[i];
   double m = (double)(next() >> 11) / 9007199254740992.0 + 0.5;
   int e = (int)(next() % 80) - 40;
   return ((next() & 1) ? -m : m) * ldexp(1.0, e);
}
static uint64_t bits(double d) { uint64_t u; memcpy(&u, &d, 8); return u; }
static double from(uint64_t u) { double d; memcpy(&d, &u, 8); return d; }
static int64_t ulp_diff(double x, double y)
{
   if (isnan(x) && isnan(y)) return 0;
   int64_t a = (int64_t)bits(x), b = (int64_t)bits(y);
   if (a < 0) a = INT64_MIN - a;
   if (b < 0) b = INT64_MIN - b;
   return a > b ? a - b : b - a;
}
static int msb32(uint32_t x) { return x ? 31 - __builtin_clz(x) : -1; }

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   struct vkt_buf bin[3] = {
      vkt_buffer(&t, N * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT),
      vkt_buffer(&t, N * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT),
      vkt_buffer(&t, N * 32 * 8, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) };
   double *ab = bin[0].map;
   uint64_t *ij = bin[1].map;
   for (int i = 0; i < N; i++) {
      ab[2 * i] = rnd_double(i);
      ab[2 * i + 1] = rnd_double((i * 7 + 3) % N);
      ij[2 * i] = next() >> (next() % 40);
      ij[2 * i + 1] = (i % 9 == 0) ? 0 : next() >> (next() % 60);
   }
   ij[2] = (uint64_t)-5; ij[3] = 3;
   struct { double k; int64_t s; } pc = { 0.3125, -7 };
   struct vkt_compute c = vkt_compute(&t, "fp64.comp", bin, 3);
   if (!t.gpu) {
      printf("COMPILED fp64.comp (no GPU: results not checked)\n");
      return vkt_done(&t, "fp64", 0);
   }
   vkt_dispatch(&t, &c, 1, &pc, sizeof(pc));
   const uint64_t *r = bin[2].map;
   int checks = 0;
   for (int i = 0; i < N; i++) {
      double a = ab[2 * i], b = ab[2 * i + 1];
      uint64_t x = ij[2 * i], y = ij[2 * i + 1];
      const uint64_t *row = r + i * 32;
      struct { int slot; double want; int ulps; } fd[] = {
         { 0, a + b, 0 }, { 1, a - b, 0 }, { 2, a * b, 0 }, { 3, a / b, 1 },
         { 4, fma(a, b, pc.k), 0 }, { 5, sqrt(fabs(a)), 2 }, { 6, 1.0 / sqrt(fabs(b)), 4 },
         { 7, floor(a), 0 }, { 8, ceil(b), 0 }, { 9, a - floor(a), 0 }, { 10, fmin(a, b), 0 }, { 11, fmax(a, b), 0 },
         { 12, (double)(float)a, 0 }, { 13, (double)(int)fmin(fmax(b, -2.0e9), 2.0e9), 0 },
         { 14, (double)(int64_t)x, 0 }, { 15, (double)y, 0 }, { 26, ab[2 * (63 - i)], 0 },
         { 30, a * 0.75 + b * 0.25, 2 }, { 31, (double)(float)x, 0 } };
      for (unsigned k = 0; k < sizeof(fd) / sizeof(fd[0]); k++) {
         double got = from(row[fd[k].slot]);
         /* inputs out of the denormal range can flush: allow either for tiny values */
         int64_t d = ulp_diff(got, fd[k].want);
         int ok = d <= fd[k].ulps || (fabs(fd[k].want) < 2.3e-308 && fabs(got) < 2.3e-308);
         if (fd[k].slot == 3 && (isinf(fd[k].want) || b == 0)) ok = 1; /* division by zero: any inf/nan */
         /* fp64 denormals may flush (shaderDenormPreserveFloat64 and
          * FlushToZero are both false): -0 / denormal may be -0 / 0 */
         if (fd[k].slot == 3 && fabs(b) < 2.3e-308) ok = 1;
         /* fma precision is inherited from a multiply then an add */
         if (fd[k].slot == 4) { volatile double m = a * b; if (ulp_diff(got, m + pc.k) <= 1) ok = 1; }
         /* double(float(a)): NIR folds the inexact f2f64(f2f32(x)) to x, as
          * every Mesa driver does (nir_opt_algebraic "~f2f64(f2f(a))") */
         if (fd[k].slot == 12 && got == a) ok = 1;
         if (fd[k].slot == 6 && b == 0) ok = 1;
         if (fd[k].slot == 30 && fabs(fd[k].want) > 1e299) ok = 1;
         checks++;
         VKT_CHECK(ok, "inv %d slot %d a=%.17g b=%.17g got %.17g want %.17g (%lld ulp)", i, fd[k].slot, a, b, got, fd[k].want, (long long)d);
      }
      uint64_t lt = (uint64_t)((int64_t)x < (int64_t)y) | ((uint64_t)(x < y) << 1);
      uint64_t cmp = (uint64_t)((a < b) | ((a == b) << 1) | ((a != a) << 2));
      double cl = fmin(fmax(a, -9.0e18), 9.0e18);
      uint64_t sg = 0; for (int j = i & ~15; j < (i & ~15) + 16; j++) sg += ij[2 * j] & 0xfffffffffffull;
      struct { int slot; uint64_t want; } id[] = {
         { 16, x + y }, { 17, x * y }, { 18, y ? x / y : 0 }, { 19, y ? x % y : 0 }, { 20, x << (y & 63) },
         { 21, (uint64_t)((int64_t)x >> (y & 63)) }, { 22, lt }, { 23, cmp }, { 24, (uint64_t)(int64_t)cl },
         { 25, (uint64_t)(pc.s * (int64_t)x) }, { 28, sg },
         { 29, (uint64_t)(int64_t)msb32((uint32_t)(x >> 32)) | ((uint64_t)__builtin_popcount((uint32_t)y) << 8) } };
      for (unsigned k = 0; k < sizeof(id) / sizeof(id[0]); k++) {
         checks++;
         uint64_t want = id[k].want;
         VKT_CHECK(row[id[k].slot] == want, "inv %d slot %d x=%llx y=%llx got %llx want %llx", i, id[k].slot,
                   (unsigned long long)x, (unsigned long long)y, (unsigned long long)row[id[k].slot], (unsigned long long)want);
      }
      checks++;
      VKT_CHECK(from(row[27]) == 16.0, "inv %d subgroup size %.17g", i, from(row[27]));
   }
   return vkt_done(&t, "fp64", checks);
}

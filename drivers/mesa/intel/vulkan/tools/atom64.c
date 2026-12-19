/* 64-bit integer, 32/64-bit float atomics on a storage buffer and in shared memory
 * (VK_KHR_shader_atomic_int64, VK_EXT_shader_atomic_float, _float2; emulated on Haswell):
 * 4096 invocations, results checked for exact totals and atomicity (unique tickets).
 *   atom64 ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#define N 4096
struct B { uint64_t c[8]; int64_t s[4]; float f[4]; double d[4]; uint64_t ret[N], ret2[N], ret3[N]; };
int main(int argc, char **argv)
{
   struct vkt t;
   int checks = 0;
   VkPhysicalDeviceShaderAtomicFloat2FeaturesEXT f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_2_FEATURES_EXT };
   VkPhysicalDeviceShaderAtomicFloatFeaturesEXT f1 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_FEATURES_EXT, .pNext = &f2 };
   const char *ext[] = { "VK_EXT_shader_atomic_float", "VK_EXT_shader_atomic_float2" };
   vkt_init(&t, argc, argv, &f1, ext, 2);   /* enables every reported feature in the chain */
   VkPhysicalDeviceVulkan12Features v12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
   VkPhysicalDeviceFeatures2 pf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &v12 };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &pf);
   printf("int64 buffer %u shared %u; f32 add buf %u shared %u; f64 add buf %u shared %u; minmax f32 %u/%u f64 %u/%u\n",
          v12.shaderBufferInt64Atomics, v12.shaderSharedInt64Atomics, f1.shaderBufferFloat32AtomicAdd, f1.shaderSharedFloat32AtomicAdd,
          f1.shaderBufferFloat64AtomicAdd, f1.shaderSharedFloat64AtomicAdd, f2.shaderBufferFloat32AtomicMinMax,
          f2.shaderSharedFloat32AtomicMinMax, f2.shaderBufferFloat64AtomicMinMax, f2.shaderSharedFloat64AtomicMinMax);
   checks++;
   VKT_CHECK(v12.shaderBufferInt64Atomics && v12.shaderSharedInt64Atomics && f1.shaderBufferFloat32AtomicAdd &&
             f1.shaderSharedFloat32AtomicAdd && f1.shaderBufferFloat64AtomicAdd && f1.shaderSharedFloat64AtomicAdd &&
             f2.shaderBufferFloat32AtomicMinMax && f2.shaderBufferFloat64AtomicMinMax, "atomic features missing");
   struct vkt_buf buf = vkt_buffer(&t, sizeof(struct B), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct B *b = buf.map;
   memset(b, 0, sizeof(*b));
   b->c[3] = ~0ull; b->s[0] = 0; b->s[1] = 0; b->c[6] = 7;
   b->f[1] = 1e9f; b->d[1] = -1.0;
   struct vkt_compute c = vkt_compute(&t, "atom64.comp", &buf, 1);
   /* one op group per submit first (a hang names its group), then all twelve together */
   const char *grp[12] = { "add64", "min/max64", "xor/or/and64", "add64 tickets", "compswap64", "xchg64",
                           "fadd32", "fadd64", "fmin32/fmax64", "shared add64", "shared fadd32", "shared fadd64" };
   if (t.gpu)
      for (int k = -1; k < 12; k++) {
         uint32_t m = k < 0 ? 4096u : 1u << k;
         /* first a single workgroup, then all */
         if (k == -1 || k == 0) {
            printf("group %s, 1 workgroup ...", k < 0 ? "add64 own address" : grp[k]); fflush(stdout);
            vkt_dispatch(&t, &c, 1, &m, 4);
            printf(" done\n"); fflush(stdout);
         }
         if (k < 0) {
            int bad = 0;
            for (int g = 0; g < 64; g++) if (b->ret3[g] != 5) bad++;
            checks++;
            VKT_CHECK(bad == 0, "add64 own address: %d of 64 wrong", bad);
            continue;
         }
         printf("group %s ...", grp[k]); fflush(stdout);
         vkt_dispatch(&t, &c, N / 64, &m, 4);
         printf(" done\n"); fflush(stdout);
      }
   memset(b, 0, sizeof(*b));
   b->c[3] = ~0ull; b->c[6] = 7; b->f[1] = 1e9f; b->d[1] = -1.0;
   uint32_t all = 0xfff;
   vkt_dispatch(&t, &c, N / 64, &all, 4);
   if (t.gpu) {
      uint64_t sum = 0; for (uint64_t g = 0; g < N; g++) sum += g;
      checks += 16;
      VKT_CHECK(b->c[0] == sum + ((uint64_t)N << 33), "add64 %llx want %llx", (unsigned long long)b->c[0], (unsigned long long)(sum + ((uint64_t)N << 33)));
      VKT_CHECK(b->s[0] == -5000000000ll, "min64 %lld", (long long)b->s[0]);
      VKT_CHECK(b->s[1] == ((int64_t)(N - 1) << 20), "max64 %lld", (long long)b->s[1]);
      uint64_t x = 0; for (unsigned g = 0; g < N; g++) x ^= 1ull << (g % 61);
      VKT_CHECK(b->c[1] == x, "xor64 %llx want %llx", (unsigned long long)b->c[1], (unsigned long long)x);
      VKT_CHECK(b->c[2] == ~0ull, "or64 %llx", (unsigned long long)b->c[2]);
      VKT_CHECK(b->c[3] == 0, "and64 %llx", (unsigned long long)b->c[3]);
      static uint8_t seen[N]; int dup = 0, wins = 0;
      for (unsigned g = 0; g < N; g++) { if (b->ret[g] >= N || seen[b->ret[g]]++) dup++; if (b->ret2[g] == 0) wins++; }
      VKT_CHECK(b->c[4] == N && dup == 0, "add64 tickets: total %llu, %d duplicate/out of range", (unsigned long long)b->c[4], dup);
      VKT_CHECK(wins == 1 && b->c[5] >= 1 && b->c[5] <= N, "compswap64: %d winners, value %llu", wins, (unsigned long long)b->c[5]);
      /* exchange: returned values + final value = {7} + {100..100+N-1} */
      static uint8_t ex[N + 1]; int bad = 0;
      for (unsigned g = 0; g < N; g++) { uint64_t r = b->ret3[g]; unsigned k = r == 7 ? N : (unsigned)(r - 100); if (k > N || ex[k]++) bad++; }
      { uint64_t r = b->c[6]; unsigned k = r == 7 ? N : (unsigned)(r - 100); if (k > N || ex[k]++) bad++; }
      VKT_CHECK(bad == 0, "xchg64: %d bad", bad);
      VKT_CHECK(b->f[0] == (float)N, "fadd32 %g", b->f[0]);
      VKT_CHECK(b->d[0] == N * 0.5, "fadd64 %g", b->d[0]);
      VKT_CHECK(b->f[1] == 0.0f, "fmin32 %g", b->f[1]);
      VKT_CHECK(b->d[1] == N - 1, "fmax64 %g", b->d[1]);
      VKT_CHECK(b->c[7] == sum, "shared add64 %llu want %llu", (unsigned long long)b->c[7], (unsigned long long)sum);
      VKT_CHECK(b->f[2] == (float)N, "shared fadd32 %g", b->f[2]);
      VKT_CHECK(b->d[2] == N * 0.25, "shared fadd64 %g", b->d[2]);
   }
   return vkt_done(&t, "atom64", checks);
}

/* VK_EXT_shader_atomic_float / _float2 check: buffer and shared float atomic
 * add, min, max and exchange (add/min/max are a compare-and-swap loop).
 *   fatomic ICD SPV_DIR     (VKT_GPU=1 dispatches and checks)
 */
#include "vkt.h"

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceShaderAtomicFloat2FeaturesEXT f2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_2_FEATURES_EXT,
      .shaderBufferFloat32AtomicMinMax = VK_TRUE, .shaderSharedFloat32AtomicMinMax = VK_TRUE };
   VkPhysicalDeviceShaderAtomicFloatFeaturesEXT f1 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_FEATURES_EXT, .pNext = &f2,
      .shaderBufferFloat32Atomics = VK_TRUE, .shaderBufferFloat32AtomicAdd = VK_TRUE,
      .shaderSharedFloat32Atomics = VK_TRUE, .shaderSharedFloat32AtomicAdd = VK_TRUE };
   const char *ext[] = { "VK_EXT_shader_atomic_float", "VK_EXT_shader_atomic_float2" };
   vkt_init(&t, argc, argv, &f1, ext, 2);
   int checks = 0;
   struct vkt_buf b = vkt_buffer(&t, (16 + 256) * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   float *f = b.map;
   memset(f, 0, (16 + 256) * 4);
   f[2] = 1000.0f; f[3] = -1000.0f;
   struct vkt_compute c = vkt_compute(&t, "fatomic.comp", &b, 1);
   checks++;
   vkt_dispatch(&t, &c, 4, NULL, 0);
   if (t.gpu) {
      checks += 5;
      VKT_CHECK(f[0] == 256.0f, "add 1.0: %g", f[0]);
      VKT_CHECK(f[1] == 32640.0f, "add id: %g", f[1]);
      VKT_CHECK(f[2] == -100.0f, "min: %g", f[2]);
      VKT_CHECK(f[3] == 155.0f, "max: %g", f[3]);
      VKT_CHECK(f[4] == 7.5f, "exchange: %g", f[4]);
      for (int g = 0; g < 4; g++) {
         checks++;
         VKT_CHECK(f[8 + g] == 32.0f, "shared sum group %d: %g", g, f[8 + g]);
      }
      unsigned char seen[256] = { 0 };
      for (int i = 0; i < 256; i++) {
         float v = f[16 + i];
         int k = (int)v;
         checks++;
         VKT_CHECK(v == (float)k && k >= 0 && k < 256 && !seen[k], "returned value %d: %g", i, v);
         if (k >= 0 && k < 256) seen[k] = 1;
      }
   }
   return vkt_done(&t, "fatomic", checks);
}

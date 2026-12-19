/* VK_EXT_shader_uniform_buffer_unsized_array check: dynamic indexing into a
 * UBO's runtime array.   ubounsized ICD SPV_DIR  (VKT_GPU=1 dispatches and checks)
 */
#include "vkt.h"

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceShaderUniformBufferUnsizedArrayFeaturesEXT uf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_UNIFORM_BUFFER_UNSIZED_ARRAY_FEATURES_EXT };
   const char *ext[] = { "VK_EXT_shader_uniform_buffer_unsized_array" };
   vkt_init(&t, argc, argv, &uf, ext, 1);
   int checks = 1;
   VKT_CHECK(uf.shaderUniformBufferUnsizedArray, "feature not reported");
   struct vkt_buf b[2] = { vkt_buffer(&t, 16 + 64 * 16, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT),
                           vkt_buffer(&t, 64 * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) };
   uint32_t *u = b[0].map;
   u[0] = 5;
   for (uint32_t i = 0; i < 64 * 4; i++) u[4 + i] = 100 * (i / 4) + i % 4;
   VkDescriptorType types[2] = { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER };
   struct vkt_compute c = vkt_compute_types(&t, "ubounsized.comp", b, 2, types);
   checks++;
   vkt_dispatch(&t, &c, 1, NULL, 0);
   if (t.gpu) {
      const uint32_t *o = b[1].map;
      for (uint32_t i = 0; i < 64; i++)
         for (uint32_t k = 0; k < 4; k++) {
            uint32_t e = 100 * ((i * 7) % 64) + k + 5;
            checks++;
            VKT_CHECK(o[i * 4 + k] == e, "o[%u].%u = %u expected %u", i, k, o[i * 4 + k], e);
         }
   }
   return vkt_done(&t, "ubounsized", checks);
}

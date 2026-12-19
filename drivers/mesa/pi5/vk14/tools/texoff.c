/* {uniform,storage}TexelBufferOffsetSingleTexelAlignment: a uniform texel
 * buffer view at byte offset 4 and a storage texel buffer view at byte
 * offset 12 (R32_UINT, 40 texels each). Fetches, stores, loads, sizes, and
 * out-of-bounds fetches (index 40..63 and -1 return 0 with robustness) must
 * all see the view, not the 64-byte aligned address below it; the words
 * before and after the storage view must stay untouched.
 *   texoff ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#define N 40
#define S 0xdead0000u

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   VkPhysicalDeviceVulkan13Properties p13 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES };
   VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p13 };
   t.vkGetPhysicalDeviceProperties2(t.pd, &p2);
   checks++;
   VKT_CHECK(p13.uniformTexelBufferOffsetSingleTexelAlignment && p13.storageTexelBufferOffsetSingleTexelAlignment,
             "single texel alignment uniform %d storage %d", p13.uniformTexelBufferOffsetSingleTexelAlignment,
             p13.storageTexelBufferOffsetSingleTexelAlignment);

   struct vkt_buf src = vkt_buffer(&t, 1024, VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT);
   struct vkt_buf dst = vkt_buffer(&t, 1024, VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT);
   struct vkt_buf out = vkt_buffer(&t, 1024, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   uint32_t *sm = src.map, *dm = dst.map, *om = out.map;
   for (uint32_t k = 0; k < 256; k++) { sm[k] = 0x10000 + k; dm[k] = S + k; om[k] = 0xffffffffu; }

   VkBufferViewCreateInfo bvi = { .sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, .buffer = src.b,
                                  .format = VK_FORMAT_R32_UINT, .offset = 4, .range = N * 4 };
   VkBufferView uv, sv;
   VKR(t.vkCreateBufferView(t.dev, &bvi, NULL, &uv));
   bvi.buffer = dst.b; bvi.offset = 12;
   VKR(t.vkCreateBufferView(t.dev, &bvi, NULL, &sv));

   VkDescriptorSetLayoutBinding b[3] = {
      { 0, VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 1, VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 3, .pBindings = b };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                 .module = vkt_shader(&t, "texoff.comp"), .pName = "main" } };
   VkPipeline p; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &p));
   VkDescriptorPoolSize ps[3] = { { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1 }, { VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1 },
                                  { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 3, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   VkDescriptorBufferInfo obi = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w[3] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, .pTexelBufferView = &uv },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, .pTexelBufferView = &sv },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 2, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &obi } };
   t.vkUpdateDescriptorSets(t.dev, 3, w, 0, NULL);

   VkCommandBuffer cb = vkt_begin(&t);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
   t.vkCmdDispatch(cb, 1, 1, 1);
   vkt_submit(&t, cb);
   checks++;
   if (t.gpu) {
      for (uint32_t i = 0; i < 64; i++) {
         uint32_t e = i < N ? 0x10000 + 1 + i : 0;
         checks++;
         VKT_CHECK(om[i] == e, "texelFetch(u, %u) = %x expected %x", i, om[i], e);
         uint32_t el = i < N ? 0x10000 + 1 + i + 1000 : 0;
         checks++;
         VKT_CHECK(om[64 + i] == el, "imageLoad(s, %u) = %x expected %x", i, om[64 + i], el);
      }
      checks += 3;
      VKT_CHECK(om[128] == N && om[129] == N, "sizes %u %u", om[128], om[129]);
      VKT_CHECK(om[130] == 0, "texelFetch(u, -1) = %x", om[130]);
      for (uint32_t k = 0; k < 256; k++) {
         uint32_t e = k >= 3 && k < 3 + N ? 0x10000 + (k - 3) + 1 + 1000 : S + k;
         if (dm[k] != e) { VKT_CHECK(0, "storage buffer word %u = %x expected %x", k, dm[k], e); break; }
      }
   }
   return vkt_done(&t, "texoff", checks);
}

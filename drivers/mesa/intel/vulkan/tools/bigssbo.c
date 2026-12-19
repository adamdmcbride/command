/* Storage-buffer arrays past the binding table (Command HasVK on Haswell, arena path):
 * 1000 SSBOs in a variable-count, partially bound, update-after-bind array; nonuniform reads,
 * atomics and .length() (the descriptor range), next to a binding-table SSBO (output).
 *   bigssbo ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#define NB 1000
#define NI 1024
int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   VkPhysicalDeviceVulkan12Properties p12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES };
   VkPhysicalDeviceProperties2 pp2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p12 };
   t.vkGetPhysicalDeviceProperties2(t.pd, &pp2);
   printf("UAB storage buffers per stage %u per set %u\n", p12.maxPerStageDescriptorUpdateAfterBindStorageBuffers,
          p12.maxDescriptorSetUpdateAfterBindStorageBuffers);
   const VkDeviceSize slot = 256;
   struct vkt_buf src = vkt_buffer(&t, NB * slot, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(src.map, 0, NB * slot);
   for (int k = 0; k < NB; k++) *(uint32_t *)((char *)src.map + k * slot) = 5000 + k;
   struct vkt_buf out = vkt_buffer(&t, NI * 8, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(out.map, 0xff, NI * 8);
   const VkDescriptorBindingFlags uab = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
                                        VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT;
   VkDescriptorBindingFlags bf[2] = { 0, uab };
   VkDescriptorSetLayoutBindingFlagsCreateInfo bfi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, .bindingCount = 2, .pBindingFlags = bf };
   VkDescriptorSetLayoutBinding bd[2] = {
      { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4096, VK_SHADER_STAGE_COMPUTE_BIT, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &bfi,
      .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, .bindingCount = 2, .pBindings = bd };
   VkDescriptorSetVariableDescriptorCountLayoutSupport vs = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_LAYOUT_SUPPORT };
   VkDescriptorSetLayoutSupport sup = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT, .pNext = &vs };
   t.vkGetDescriptorSetLayoutSupport(t.dev, &lci, &sup);
   printf("layout support %u maxVariableDescriptorCount %u\n", sup.supported, vs.maxVariableDescriptorCount);
   checks++; VKT_CHECK(sup.supported && vs.maxVariableDescriptorCount >= 4096, "layout support %u maxVariable %u", sup.supported, vs.maxVariableDescriptorCount);
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(&t, "bigssbo.comp"), .pName = "main" } };
   VkPipeline cp; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp));
   VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 + 4096 };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
      .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   uint32_t cnt = NB;
   VkDescriptorSetVariableDescriptorCountAllocateInfo vai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO,
      .descriptorSetCount = 1, .pDescriptorCounts = &cnt };
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .pNext = &vai, .descriptorPool = dp,
      .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   static VkDescriptorBufferInfo bi[NB];
   for (int k = 0; k < NB; k++) bi[k] = (VkDescriptorBufferInfo){ src.b, k * slot, 16 + 4 * (k % 5) };
   VkDescriptorBufferInfo ob = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w[2] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &ob },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = NB, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = bi } };
   t.vkUpdateDescriptorSets(t.dev, 2, w, 0, NULL);
   VkCommandBuffer cb = vkt_begin(&t);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
   t.vkCmdDispatch(cb, NI / 64, 1, 1);
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   vkt_submit(&t, cb);
   if (t.gpu) {
      static int hits[NB];
      for (int g = 0; g < NI; g++) {
         int i = (int)(((uint32_t)g * 7919u) % 1000u); hits[i]++;
         uint32_t *o = (uint32_t *)out.map + 2 * g;
         checks += 2;
         VKT_CHECK(o[0] == 5000u + i, "invocation %d buffer %d: value %u want %u", g, i, o[0], 5000 + i);
         VKT_CHECK(o[1] == (uint32_t)(i % 5), "invocation %d buffer %d: length %u want %d", g, i, o[1], i % 5);
      }
      for (int k = 0; k < NB; k++) {
         uint32_t c = *(uint32_t *)((char *)src.map + k * slot + 4);
         checks++;
         VKT_CHECK(c == (uint32_t)hits[k], "buffer %d: atomic count %u want %d", k, c, hits[k]);
      }
   }
   return vkt_done(&t, "bigssbo", checks);
}

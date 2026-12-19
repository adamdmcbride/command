/* Descriptor indexing check: storage buffer, uniform texel buffer, storage
 * texel buffer and uniform buffer arrays larger than the descriptor maps,
 * with UPDATE_AFTER_BIND (descriptors written after recording),
 * PARTIALLY_BOUND and VARIABLE_DESCRIPTOR_COUNT, indexed non-uniformly.
 *   descidx ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 * Set 2 holds an update-after-bind inline uniform block, written after
 * recording too.
 * Needs V3DV_DESCRIPTOR_INDEXING=1 until that is the default.
 */
#include "vkt.h"
#define N 32 /* invocations */

int main(int argc, char **argv)
{
   struct vkt t;
   const char *exts[] = { "VK_EXT_descriptor_indexing" };
   VkPhysicalDeviceInlineUniformBlockFeatures iub = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INLINE_UNIFORM_BLOCK_FEATURES,
      .inlineUniformBlock = VK_TRUE, .descriptorBindingInlineUniformBlockUpdateAfterBind = VK_TRUE };
   VkPhysicalDeviceDescriptorIndexingFeatures di = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES,
      .shaderUniformBufferArrayNonUniformIndexing = VK_TRUE, .shaderStorageBufferArrayNonUniformIndexing = VK_TRUE,
      .shaderUniformTexelBufferArrayNonUniformIndexing = VK_TRUE, .shaderStorageTexelBufferArrayNonUniformIndexing = VK_TRUE,
      .descriptorBindingUniformBufferUpdateAfterBind = VK_TRUE, .descriptorBindingStorageBufferUpdateAfterBind = VK_TRUE,
      .descriptorBindingUniformTexelBufferUpdateAfterBind = VK_TRUE, .descriptorBindingStorageTexelBufferUpdateAfterBind = VK_TRUE,
      .descriptorBindingPartiallyBound = VK_TRUE, .descriptorBindingVariableDescriptorCount = VK_TRUE,
      .runtimeDescriptorArray = VK_TRUE, .descriptorBindingUpdateUnusedWhilePending = VK_TRUE,
      .pNext = &iub };
   setenv("V3DV_DESCRIPTOR_INDEXING", "1", 0);
   vkt_init(&t, argc, argv, &di, exts, 1);
   int checks = 0;

   VkPhysicalDeviceDescriptorIndexingProperties dip = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES };
   VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &dip };
   t.vkGetPhysicalDeviceProperties2(t.pd, &p2);
   if (dip.maxPerStageDescriptorUpdateAfterBindStorageBuffers < 64 || dip.maxUpdateAfterBindDescriptorsInAllPools < 500000) {
      printf("FAIL limits uab ssbo %u all %u\n", dip.maxPerStageDescriptorUpdateAfterBindStorageBuffers,
             dip.maxUpdateAfterBindDescriptorsInAllPools);
      vkt_fail++;
   }
   checks++;

   /* buffers: 40 storage buffers of 16 bytes, uniform texel buffers of 4
    * uint elements, storage texel buffers of 4, 32 uniform buffers */
   struct vkt_buf sb = vkt_buffer(&t, 64 * 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf tb = vkt_buffer(&t, 100 * 256, VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT);
   struct vkt_buf ib = vkt_buffer(&t, 30 * 256, VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT);
   struct vkt_buf ub = vkt_buffer(&t, 32 * 256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
   struct vkt_buf out = vkt_buffer(&t, N * 8 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   uint32_t *w = sb.map; for (uint32_t k = 0; k < 64; k++) { w[k * 64] = 1000 + k; w[k * 64 + 1] = 0; }
   w = tb.map; for (uint32_t k = 0; k < 100; k++) for (uint32_t e = 0; e < 4; e++) w[k * 64 + e] = 7 * k + e;
   w = ib.map; for (uint32_t k = 0; k < 30 * 64; k++) w[k] = 0;
   w = ub.map; for (uint32_t k = 0; k < 32; k++) w[k * 64] = 5000 + k;
   memset(out.map, 0, N * 8 * 4);

   const VkDescriptorBindingFlags uab = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
                                        VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT;
   VkDescriptorBindingFlags bf[4] = { uab, uab, uab, uab | VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT };
   VkDescriptorSetLayoutBindingFlagsCreateInfo bfi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
                                                       .bindingCount = 4, .pBindingFlags = bf };
   VkDescriptorSetLayoutBinding b[4] = {
      { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 64, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 1, VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 100, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 2, VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 30, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4096, VK_SHADER_STAGE_COMPUTE_BIT, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &bfi,
      .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, .bindingCount = 4, .pBindings = b };

   VkDescriptorSetVariableDescriptorCountLayoutSupport vs = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_LAYOUT_SUPPORT };
   VkDescriptorSetLayoutSupport sup = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT, .pNext = &vs };
   t.vkGetDescriptorSetLayoutSupport(t.dev, &lci, &sup);
   if (!sup.supported || vs.maxVariableDescriptorCount < 4096) {
      printf("FAIL layout support %u variable %u\n", sup.supported, vs.maxVariableDescriptorCount);
      vkt_fail++;
   }
   checks++;

   VkDescriptorSetLayout dsl[3]; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl[0]));
   VkDescriptorSetLayoutBinding ob = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
   VkDescriptorSetLayoutCreateInfo olci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &ob };
   VKR(t.vkCreateDescriptorSetLayout(t.dev, &olci, NULL, &dsl[1]));
   VkDescriptorBindingFlags iflag = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
   VkDescriptorSetLayoutBindingFlagsCreateInfo ibfi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
                                                        .bindingCount = 1, .pBindingFlags = &iflag };
   VkDescriptorSetLayoutBinding ibl = { 0, VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK, 16, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
   VkDescriptorSetLayoutCreateInfo ilci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &ibfi,
      .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, .bindingCount = 1, .pBindings = &ibl };
   VKR(t.vkCreateDescriptorSetLayout(t.dev, &ilci, NULL, &dsl[2]));
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 3, .pSetLayouts = dsl };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                 .module = vkt_shader(&t, "descidx.comp"), .pName = "main" } };
   VkPipeline cp; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp));
   checks++;

   /* The pool holds only the 32 uniform buffers the variable binding gets */
   VkDescriptorPoolSize ps[5] = { { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 65 }, { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 100 },
                                  { VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 30 }, { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 32 },
                                  { VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK, 16 } };
   VkDescriptorPoolInlineUniformBlockCreateInfo dpii = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_INLINE_UNIFORM_BLOCK_CREATE_INFO,
                                                         .maxInlineUniformBlockBindings = 1 };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .pNext = &dpii,
      .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT, .maxSets = 3, .poolSizeCount = 5, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   uint32_t var = 32;
   VkDescriptorSetVariableDescriptorCountAllocateInfo vai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO,
                                                              .descriptorSetCount = 1, .pDescriptorCounts = &var };
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .pNext = &vai, .descriptorPool = dp,
                                        .descriptorSetCount = 1, .pSetLayouts = &dsl[0] };
   VkDescriptorSet set[3]; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &set[0]));
   VkDescriptorSetAllocateInfo odsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp,
                                         .descriptorSetCount = 1, .pSetLayouts = &dsl[1] };
   VKR(t.vkAllocateDescriptorSets(t.dev, &odsai, &set[1]));
   VkDescriptorSetAllocateInfo idsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp,
                                         .descriptorSetCount = 1, .pSetLayouts = &dsl[2] };
   VKR(t.vkAllocateDescriptorSets(t.dev, &idsai, &set[2]));
   checks++;
   VkDescriptorBufferInfo obi = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet ow = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set[1], .dstBinding = 0, .descriptorCount = 1,
                               .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &obi };
   t.vkUpdateDescriptorSets(t.dev, 1, &ow, 0, NULL);

   /* Record first: the set-0 descriptors are written after binding */
   VkCommandBuffer cb = vkt_begin(&t);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 3, set, 0, NULL);
   t.vkCmdDispatch(cb, N / 16, 1, 1);

   /* Element 40..63 of binding 0 and 50..99 of binding 1 stay unwritten
    * (partially bound, never accessed). */
   VkDescriptorBufferInfo sbi[40]; for (uint32_t k = 0; k < 40; k++) sbi[k] = (VkDescriptorBufferInfo){ sb.b, k * 256, 16 };
   VkDescriptorBufferInfo ubi[32]; for (uint32_t k = 0; k < 32; k++) ubi[k] = (VkDescriptorBufferInfo){ ub.b, k * 256, 16 };
   VkBufferView tv[100], iv[30];
   for (uint32_t k = 0; k < 100; k++) {
      VkBufferViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, .buffer = tb.b, .format = VK_FORMAT_R32_UINT,
                                     .offset = k * 256, .range = 16 };
      VKR(t.vkCreateBufferView(t.dev, &vci, NULL, &tv[k]));
   }
   for (uint32_t k = 0; k < 30; k++) {
      VkBufferViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, .buffer = ib.b, .format = VK_FORMAT_R32_UINT,
                                     .offset = k * 256, .range = 16 };
      VKR(t.vkCreateBufferView(t.dev, &vci, NULL, &iv[k]));
   }
   VkWriteDescriptorSet ws[4] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set[0], .dstBinding = 0, .descriptorCount = 40,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = sbi },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set[0], .dstBinding = 1, .descriptorCount = 100,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, .pTexelBufferView = tv },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set[0], .dstBinding = 2, .descriptorCount = 30,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, .pTexelBufferView = iv },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set[0], .dstBinding = 3, .descriptorCount = 32,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = ubi } };
   t.vkUpdateDescriptorSets(t.dev, 4, ws, 0, NULL);
   const uint32_t inline_data[4] = { 1, 0xc0ffee, 3, 4 };
   VkWriteDescriptorSetInlineUniformBlock wib = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_INLINE_UNIFORM_BLOCK,
                                                  .dataSize = 16, .pData = inline_data };
   VkWriteDescriptorSet iw = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .pNext = &wib, .dstSet = set[2], .dstBinding = 0,
                               .descriptorCount = 16, .descriptorType = VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK };
   t.vkUpdateDescriptorSets(t.dev, 1, &iw, 0, NULL);
   vkt_submit(&t, cb);
   checks++;

   if (t.gpu) {
      uint32_t *o = out.map, *s = sb.map, *im = ib.map;
      for (uint32_t i = 0; i < N; i++) {
         uint32_t want[8] = { 1000 + i % 40, 7 * ((i * 3) % 100) + 1, 5000 + i % 32, 4, 4, 4, 7 * 7 + 2, 0xc0ffee };
         for (uint32_t c = 0; c < 8; c++) {
            if (o[i * 8 + c] != want[c]) {
               printf("FAIL inv %u comp %u got %u want %u\n", i, c, o[i * 8 + c], want[c]);
               vkt_fail++;
            }
         }
      }
      for (uint32_t k = 0; k < 40; k++) {
         if (s[k * 64 + 1] != (k < N ? 1u : 0u)) { printf("FAIL atomic %u got %u\n", k, s[k * 64 + 1]); vkt_fail++; }
      }
      for (uint32_t i = 0; i < N; i++) {
         if (im[(i % 30) * 64 + i / 30] != i + 1) { printf("FAIL imageStore %u got %u\n", i, im[(i % 30) * 64 + i / 30]); vkt_fail++; }
      }
      checks += 3;
   }
   return vkt_done(&t, "descidx", checks);
}

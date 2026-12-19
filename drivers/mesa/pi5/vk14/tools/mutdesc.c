/* VK_EXT_mutable_descriptor_type: one mutable array of 8 descriptors whose
 * element k is written as storage buffer, uniform texel buffer, storage
 * texel buffer or uniform buffer (k & 3), read by mutdesc.comp with
 * non-uniform and constant indices. Element 4 is then copied from a plain
 * storage-buffer set and element 5 from mutable element 1.
 * Variant 0 writes before recording; variant 1 is update-after-bind and
 * partially bound (the bindless path) and writes after recording.
 *   mutdesc ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"

static const VkDescriptorType mtypes[4] = {
   VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
   VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER };

static int run(struct vkt *t, int uab, int *checks)
{
   struct vkt_buf sb = vkt_buffer(t, 9 * 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf ub = vkt_buffer(t, 8 * 256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
   struct vkt_buf tb = vkt_buffer(t, 8 * 256, VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT);
   struct vkt_buf ib = vkt_buffer(t, 8 * 256, VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT);
   struct vkt_buf out = vkt_buffer(t, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   uint32_t *w;
   w = sb.map; for (uint32_t k = 0; k < 9; k++) w[k * 64] = 100 + k;
   w = ub.map; for (uint32_t k = 0; k < 8; k++) w[k * 64] = 300 + k;
   w = tb.map; for (uint32_t k = 0; k < 8; k++) for (uint32_t e = 0; e < 4; e++) w[k * 64 + e] = 1000 + k * 10 + e;
   w = ib.map; for (uint32_t k = 0; k < 8; k++) for (uint32_t e = 0; e < 4; e++) w[k * 64 + e] = 2000 + k * 10 + e;
   memset(out.map, 0xff, 64);

   VkMutableDescriptorTypeListEXT lists[2] = { { 4, mtypes }, { 0, NULL } };
   VkMutableDescriptorTypeCreateInfoEXT mci = { .sType = VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT,
                                                .mutableDescriptorTypeListCount = 2, .pMutableDescriptorTypeLists = lists };
   const VkDescriptorBindingFlags bf[2] = {
      uab ? VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT : 0, 0 };
   VkDescriptorSetLayoutBindingFlagsCreateInfo bfi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
                                                       .pNext = &mci, .bindingCount = 2, .pBindingFlags = bf };
   /* listed out of binding order: the type lists follow pBindings */
   VkDescriptorSetLayoutBinding b[2] = {
      { 0, VK_DESCRIPTOR_TYPE_MUTABLE_EXT, 8, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &bfi,
      .flags = uab ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT : 0, .bindingCount = 2, .pBindings = b };
   VkDescriptorSetLayoutSupport sup = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT };
   t->vkGetDescriptorSetLayoutSupport(t->dev, &lci, &sup);
   (*checks)++;
   VKT_CHECK(sup.supported, "variant %d: mutable layout not supported", uab);
   VkDescriptorSetLayout dsl; VKR(t->vkCreateDescriptorSetLayout(t->dev, &lci, NULL, &dsl));
   VkDescriptorSetLayoutBinding pb = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
   VkDescriptorSetLayoutCreateInfo plci0 = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &pb };
   VkDescriptorSetLayout pdsl; VKR(t->vkCreateDescriptorSetLayout(t->dev, &plci0, NULL, &pdsl));

   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
   VkPipelineLayout pl; VKR(t->vkCreatePipelineLayout(t->dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                 .module = vkt_shader(t, "mutdesc.comp"), .pName = "main" } };
   VkPipeline cp; VKR(t->vkCreateComputePipelines(t->dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp));
   (*checks)++;

   /* pool: 8 mutable descriptors of the same type list, plus 2 storage buffers */
   VkMutableDescriptorTypeListEXT plists[2] = { { 4, mtypes }, { 0, NULL } };
   VkMutableDescriptorTypeCreateInfoEXT pmci = { .sType = VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT,
                                                 .mutableDescriptorTypeListCount = 2, .pMutableDescriptorTypeLists = plists };
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_MUTABLE_EXT, 8 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .pNext = &pmci,
      .flags = uab ? VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT : 0, .maxSets = 2, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t->vkCreateDescriptorPool(t->dev, &dpci, NULL, &dp));
   VkDescriptorSet set, pset;
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp,
                                        .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VKR(t->vkAllocateDescriptorSets(t->dev, &dsai, &set));
   dsai.pSetLayouts = &pdsl;
   VKR(t->vkAllocateDescriptorSets(t->dev, &dsai, &pset));

   VkBufferView tv[8], iv[8];
   for (uint32_t k = 0; k < 8; k++) {
      VkBufferViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, .buffer = tb.b,
                                     .format = VK_FORMAT_R32_UINT, .offset = k * 256, .range = 16 };
      VKR(t->vkCreateBufferView(t->dev, &vci, NULL, &tv[k]));
      vci.buffer = ib.b;
      VKR(t->vkCreateBufferView(t->dev, &vci, NULL, &iv[k]));
   }
   VkDescriptorBufferInfo obi = { out.b, 0, VK_WHOLE_SIZE };
   VkDescriptorBufferInfo pbi = { sb.b, 8 * 256, 16 };
   VkWriteDescriptorSet ow[2] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &obi },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = pset, .dstBinding = 0, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &pbi } };
   t->vkUpdateDescriptorSets(t->dev, 2, ow, 0, NULL);

   VkDescriptorBufferInfo bi[8];
   VkWriteDescriptorSet ws[8];
   for (uint32_t k = 0; k < 8; k++) {
      ws[k] = (VkWriteDescriptorSet){ .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0,
                                      .dstArrayElement = k, .descriptorCount = 1, .descriptorType = mtypes[k & 3] };
      if ((k & 3) == 0) { bi[k] = (VkDescriptorBufferInfo){ sb.b, k * 256, 16 }; ws[k].pBufferInfo = &bi[k]; }
      if ((k & 3) == 3) { bi[k] = (VkDescriptorBufferInfo){ ub.b, k * 256, 16 }; ws[k].pBufferInfo = &bi[k]; }
      if ((k & 3) == 1) ws[k].pTexelBufferView = &tv[k];
      if ((k & 3) == 2) ws[k].pTexelBufferView = &iv[k];
   }
   VkCopyDescriptorSet cs[2] = {
      { .sType = VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET, .srcSet = pset, .srcBinding = 0, .srcArrayElement = 0,
        .dstSet = set, .dstBinding = 0, .dstArrayElement = 4, .descriptorCount = 1 },
      { .sType = VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET, .srcSet = set, .srcBinding = 0, .srcArrayElement = 1,
        .dstSet = set, .dstBinding = 0, .dstArrayElement = 5, .descriptorCount = 1 } };

   if (!uab) t->vkUpdateDescriptorSets(t->dev, 8, ws, 2, cs);
   VkCommandBuffer cb = vkt_begin(t);
   t->vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
   t->vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set, 0, NULL);
   t->vkCmdDispatch(cb, 1, 1, 1);
   if (uab) t->vkUpdateDescriptorSets(t->dev, 8, ws, 2, cs);
   vkt_submit(t, cb);
   (*checks)++;

   if (t->gpu) {
      const uint32_t *o = out.map;
      const uint32_t want[12] = { 100, 1011, 2022, 303, 108, 1011, 2062, 307,
                                  108, 1010, 2063, 307 };
      for (uint32_t i = 0; i < 12; i++) {
         (*checks)++;
         VKT_CHECK(o[i] == want[i], "variant %d o[%u] = %u expected %u", uab, i, o[i], want[i]);
      }
   }
   return 0;
}

int main(int argc, char **argv)
{
   struct vkt t;
   const char *exts[] = { "VK_EXT_mutable_descriptor_type" };
   VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT mf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_EXT,
                                                           .mutableDescriptorType = VK_TRUE };
   setenv("V3DV_DESCRIPTOR_INDEXING", "1", 0);
   vkt_init(&t, argc, argv, &mf, exts, 1);
   int checks = 0;

   VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT q = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_EXT };
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &q };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &f2);
   checks++;
   VKT_CHECK(q.mutableDescriptorType, "mutableDescriptorType not reported");

   run(&t, 0, &checks);
   run(&t, 1, &checks);
   if (!t.gpu) printf("RECORDED mutdesc (no GPU: values not checked)\n");
   return vkt_done(&t, "mutdesc", checks);
}

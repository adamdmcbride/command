/* Descriptor indexing within the binding table (Command HasVK on Haswell):
 * nonuniformEXT indices into a runtime array of 48 sampled images (variable count, layout
 * maximum 64, partially bound, update-after-bind) and 8 SSBOs (update-after-bind). The command
 * buffer is recorded before the descriptors are written, submitted, then the descriptors are
 * rewritten (permuted) and the same command buffer is submitted again.
 *   dix ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#define NT 48
#define NB 8
static void col(int t, uint8_t *c) { c[0] = t * 5; c[1] = 255 - t * 3; c[2] = (t * 37) & 255; c[3] = 255; }
int main(int argc, char **argv)
{
   struct vkt t;
   /* vkt_init enables every reported core feature (the descriptor indexing ones included) */
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   /* 48 1x1 textures */
   VkImage img[NT]; VkImageView view[NT];
   struct vkt_buf up = vkt_buffer(&t, NT * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   VkCommandBuffer cb = vkt_begin(&t);
   for (int k = 0; k < NT; k++) {
      col(k, (uint8_t *)up.map + 4 * k);
      VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
         .extent = { 1, 1, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = 1, .tiling = VK_IMAGE_TILING_OPTIMAL,
         .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
      VKR(t.vkCreateImage(t.dev, &ici, NULL, &img[k]));
      VkMemoryRequirements mr; t.vkGetImageMemoryRequirements(t.dev, img[k], &mr);
      VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = vkt_memtype(&t, mr.memoryTypeBits, 0) };
      VkDeviceMemory m; VKR(t.vkAllocateMemory(t.dev, &mai, NULL, &m)); VKR(t.vkBindImageMemory(t.dev, img[k], m, 0));
      VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
         .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .image = img[k],
         .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .subresourceRange = { 1, 0, 1, 0, 1 } };
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
      VkBufferImageCopy r = { .bufferOffset = 4 * k, .imageSubresource = { 1, 0, 0, 1 }, .imageExtent = { 1, 1, 1 } };
      t.vkCmdCopyBufferToImage(cb, up.b, img[k], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
      ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
      ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; ib.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
      VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img[k], .viewType = VK_IMAGE_VIEW_TYPE_2D,
         .format = VK_FORMAT_R8G8B8A8_UNORM, .subresourceRange = { 1, 0, 1, 0, 1 } };
      VKR(t.vkCreateImageView(t.dev, &vci, NULL, &view[k]));
   }
   vkt_submit(&t, cb);
   struct vkt_buf bufs[NB];
   for (int k = 0; k < NB; k++) { bufs[k] = vkt_buffer(&t, 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); *(uint32_t *)bufs[k].map = 1000 + k; }
   struct vkt_buf out = vkt_buffer(&t, 64 * 16 + 64 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
   VkSampler smp; VKR(t.vkCreateSampler(t.dev, &sci, NULL, &smp));
   /* layout */
   const VkDescriptorBindingFlags uab = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT;
   VkDescriptorBindingFlags bf[4] = { 0, 0, uab, uab | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT };
   VkDescriptorSetLayoutBindingFlagsCreateInfo bfi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, .bindingCount = 4, .pBindingFlags = bf };
   VkDescriptorSetLayoutBinding bd[4] = {
      { 0, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NB, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 64, VK_SHADER_STAGE_COMPUTE_BIT, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &bfi,
      .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, .bindingCount = 4, .pBindings = bd };
   VkDescriptorSetVariableDescriptorCountLayoutSupport vs = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_LAYOUT_SUPPORT };
   VkDescriptorSetLayoutSupport sup = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT, .pNext = &vs };
   t.vkGetDescriptorSetLayoutSupport(t.dev, &lci, &sup);
   checks++; VKT_CHECK(sup.supported && vs.maxVariableDescriptorCount >= NT, "layout support %u maxVariable %u", sup.supported, vs.maxVariableDescriptorCount);
   printf("maxVariableDescriptorCount %u\n", vs.maxVariableDescriptorCount);
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(&t, "dix.comp"), .pName = "main" } };
   VkPipeline cp; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp));
   VkDescriptorPoolSize ps[3] = { { VK_DESCRIPTOR_TYPE_SAMPLER, 1 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 + NB }, { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 64 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
      .maxSets = 1, .poolSizeCount = 3, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   uint32_t cnt = NT;
   VkDescriptorSetVariableDescriptorCountAllocateInfo vai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO,
      .descriptorSetCount = 1, .pDescriptorCounts = &cnt };
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .pNext = &vai, .descriptorPool = dp,
      .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   VkDescriptorImageInfo si = { smp, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED };
   VkDescriptorBufferInfo ob = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w0[2] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER, .pImageInfo = &si },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &ob } };
   t.vkUpdateDescriptorSets(t.dev, 2, w0, 0, NULL);
   /* record before the update-after-bind descriptors are written */
   VkCommandBuffer rec;
   VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = t.pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
   VKR(t.vkAllocateCommandBuffers(t.dev, &cai, &rec));
   VkCommandBufferBeginInfo cbi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
   VKR(t.vkBeginCommandBuffer(rec, &cbi));
   t.vkCmdBindPipeline(rec, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
   t.vkCmdBindDescriptorSets(rec, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
   t.vkCmdDispatch(rec, 1, 1, 1);
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t.vkCmdPipelineBarrier(rec, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   VKR(t.vkEndCommandBuffer(rec));
   for (int pass = 0; pass < 2; pass++) {
      VkDescriptorImageInfo ii[NT]; VkDescriptorBufferInfo bi[NB];
      for (int k = 0; k < NT; k++) ii[k] = (VkDescriptorImageInfo){ VK_NULL_HANDLE, view[pass ? NT - 1 - k : k], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
      for (int k = 0; k < NB; k++) bi[k] = (VkDescriptorBufferInfo){ bufs[pass ? NB - 1 - k : k].b, 0, VK_WHOLE_SIZE };
      VkWriteDescriptorSet w[2] = {
         { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 2, .descriptorCount = NB, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = bi },
         { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 3, .descriptorCount = NT, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = ii } };
      t.vkUpdateDescriptorSets(t.dev, 2, w, 0, NULL);
      memset(out.map, 0, 64 * 20);
      VkSubmitInfo sub = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &rec };
      VKR(t.vkQueueSubmit(t.q, 1, &sub, VK_NULL_HANDLE));
      VKR(t.vkQueueWaitIdle(t.q));
      if (!t.gpu) continue;
      float *c = out.map; uint32_t *u = (uint32_t *)((char *)out.map + 64 * 16);
      for (int i = 0; i < 64; i++) {
         int tt = (i * 7) % 48; if (pass) tt = NT - 1 - tt;
         uint8_t e[4]; col(tt, e);
         int ok = 1;
         for (int ch = 0; ch < 4; ch++) { float d = c[i * 4 + ch] - e[ch] / 255.0f; if (d > 0.002f || d < -0.002f) ok = 0; }
         checks += 2;
         VKT_CHECK(ok, "pass %d texel %d (tex %d): %g %g %g %g want %u %u %u %u", pass, i, tt, c[i*4], c[i*4+1], c[i*4+2], c[i*4+3], e[0], e[1], e[2], e[3]);
         uint32_t wb = 1000 + (pass ? NB - 1 - i % 8 : i % 8);
         VKT_CHECK(u[i] == wb, "pass %d ssbo %d: %u want %u", pass, i, u[i], wb);
      }
   }
   return vkt_done(&t, "dix", checks);
}

/* 200 descriptors of one type in one compute stage, through the binding table (Command HasVK on
 * Haswell): sampled images (200 views of a 200-layer image, texelFetch), storage buffers
 * (199 + output), uniform buffers (200). Each value read back individually.
 *   bt200 ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#define N 200
static uint32_t col(int k) { return (uint32_t)(k * 5 & 255) | (uint32_t)(255 - k) << 8 | (uint32_t)(k * 37 & 255) << 16 | 0xffu << 24; }
static VkPipeline pipe(struct vkt *t, const char *spv, VkDescriptorSetLayout dsl, VkPipelineLayout *pl)
{
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
   VKR(t->vkCreatePipelineLayout(t->dev, &plci, NULL, pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = *pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(t, spv), .pName = "main" } };
   VkPipeline p; VKR(t->vkCreateComputePipelines(t->dev, VK_NULL_HANDLE, 1, &cci, NULL, &p));
   return p;
}
static VkDescriptorSet set_for(struct vkt *t, VkDescriptorSetLayout dsl)
{
   VkDescriptorPoolSize ps[4] = { { VK_DESCRIPTOR_TYPE_SAMPLER, 1 }, { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, N },
                                  { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, N }, { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, N } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 4, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t->vkCreateDescriptorPool(t->dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t->vkAllocateDescriptorSets(t->dev, &dsai, &ds));
   return ds;
}
static void run(struct vkt *t, VkPipeline p, VkPipelineLayout pl, VkDescriptorSet ds)
{
   VkCommandBuffer cb = vkt_begin(t);
   t->vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p);
   t->vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
   t->vkCmdDispatch(cb, 1, 1, 1);
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   vkt_submit(t, cb);
}
int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   VkPhysicalDeviceProperties pp = t.props;
   const VkPhysicalDeviceLimits *L = &pp.limits;
   printf("limits: sampled %u ssbo %u ubo %u resources %u; set sampled %u ssbo %u ubo %u\n",
          L->maxPerStageDescriptorSampledImages, L->maxPerStageDescriptorStorageBuffers, L->maxPerStageDescriptorUniformBuffers,
          L->maxPerStageResources, L->maxDescriptorSetSampledImages, L->maxDescriptorSetStorageBuffers, L->maxDescriptorSetUniformBuffers);
   checks += 3;
   VKT_CHECK(L->maxPerStageDescriptorSampledImages >= N && L->maxDescriptorSetSampledImages >= 1800, "sampled image limits");
   VKT_CHECK(L->maxPerStageDescriptorStorageBuffers >= N && L->maxDescriptorSetStorageBuffers >= 1800, "storage buffer limits");
   VKT_CHECK(L->maxPerStageDescriptorUniformBuffers >= N && L->maxDescriptorSetUniformBuffers >= 1800, "uniform buffer limits");
   struct vkt_buf out = vkt_buffer(&t, N * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   VkDescriptorBufferInfo ob = { out.b, 0, VK_WHOLE_SIZE };

   /* 1: sampled images */
   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
      .extent = { 1, 1, 1 }, .mipLevels = 1, .arrayLayers = N, .samples = 1, .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
   VkImage img; VKR(t.vkCreateImage(t.dev, &ici, NULL, &img));
   VkMemoryRequirements mr; t.vkGetImageMemoryRequirements(t.dev, img, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = vkt_memtype(&t, mr.memoryTypeBits, 0) };
   VkDeviceMemory im; VKR(t.vkAllocateMemory(t.dev, &mai, NULL, &im)); VKR(t.vkBindImageMemory(t.dev, img, im, 0));
   struct vkt_buf up = vkt_buffer(&t, N * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   for (int k = 0; k < N; k++) ((uint32_t *)up.map)[k] = col(k);
   VkCommandBuffer cb = vkt_begin(&t);
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .image = img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .subresourceRange = { 1, 0, 1, 0, N } };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   VkBufferImageCopy r = { .imageSubresource = { 1, 0, 0, N }, .imageExtent = { 1, 1, 1 } };
   t.vkCmdCopyBufferToImage(cb, up.b, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
   ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
   ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; ib.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   vkt_submit(&t, cb);
   VkDescriptorImageInfo ii[N];
   for (int k = 0; k < N; k++) {
      VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
         .format = VK_FORMAT_R8G8B8A8_UNORM, .subresourceRange = { 1, 0, 1, k, 1 } };
      VkImageView v; VKR(t.vkCreateImageView(t.dev, &vci, NULL, &v));
      ii[k] = (VkDescriptorImageInfo){ VK_NULL_HANDLE, v, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
   }
   VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
   VkSampler smp; VKR(t.vkCreateSampler(t.dev, &sci, NULL, &smp));
   {
      VkDescriptorSetLayoutBinding bd[3] = {
         { 0, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
         { 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, N, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
         { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL } };
      VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 3, .pBindings = bd };
      VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
      VkPipelineLayout pl; VkPipeline p = pipe(&t, "bt200t.comp", dsl, &pl);
      VkDescriptorSet ds = set_for(&t, dsl);
      VkDescriptorImageInfo si = { smp, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED };
      VkWriteDescriptorSet w[3] = {
         { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER, .pImageInfo = &si },
         { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = N, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = ii },
         { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 2, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &ob } };
      t.vkUpdateDescriptorSets(t.dev, 3, w, 0, NULL);
      memset(out.map, 0, N * 4);
      run(&t, p, pl, ds);
      if (t.gpu) for (int k = 0; k < N; k++) {
         checks++; uint32_t g = ((uint32_t *)out.map)[k];
         VKT_CHECK(g == col(k), "sampled image %d: %08x want %08x", k, g, col(k));
      }
   }
   /* 2: storage buffers, 3: uniform buffers (one buffer, 256-byte slots) */
   VkDeviceSize slot = 256;
   if (L->minStorageBufferOffsetAlignment > slot) slot = L->minStorageBufferOffsetAlignment;
   if (L->minUniformBufferOffsetAlignment > slot) slot = L->minUniformBufferOffsetAlignment;
   struct vkt_buf src = vkt_buffer(&t, N * slot, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
   for (int k = 0; k < N; k++) *(uint32_t *)((char *)src.map + k * slot) = 7000 + k * 3;
   for (int pass = 0; pass < 2; pass++) {
      const VkDescriptorType ty = pass ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      const uint32_t n = pass ? N : N - 1;
      VkDescriptorSetLayoutBinding bd[2] = {
         { 0, ty, n, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
         { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL } };
      VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = bd };
      VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
      VkPipelineLayout pl; VkPipeline p = pipe(&t, pass ? "bt200u.comp" : "bt200b.comp", dsl, &pl);
      VkDescriptorSet ds = set_for(&t, dsl);
      VkDescriptorBufferInfo bi[N];
      for (uint32_t k = 0; k < n; k++) bi[k] = (VkDescriptorBufferInfo){ src.b, k * slot, 16 };
      VkWriteDescriptorSet w[2] = {
         { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = n, .descriptorType = ty, .pBufferInfo = bi },
         { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &ob } };
      t.vkUpdateDescriptorSets(t.dev, 2, w, 0, NULL);
      memset(out.map, 0, N * 4);
      run(&t, p, pl, ds);
      if (t.gpu) for (uint32_t k = 0; k < n; k++) {
         checks++; uint32_t g = ((uint32_t *)out.map)[k];
         VKT_CHECK(g == 7000 + k * 3, "%s %u: %u want %u", pass ? "uniform buffer" : "storage buffer", k, g, 7000 + k * 3);
      }
   }
   return vkt_done(&t, "bt200", checks);
}

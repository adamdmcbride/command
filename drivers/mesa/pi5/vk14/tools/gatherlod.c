/* Hardware probe (R-0668, for samplerFilterMinmax by gathers): does the V3D
 * 7.1 TMU gather at an explicit level? A 4x4 R32_SFLOAT texture with levels
 * 1 (2x2) and 2 (1x1), every texel a distinct value, gathered at 4 points at
 * levels 0, 1 and 2 (and once without a level), clamp to edge. Expected: the
 * 2x2 footprint of that level in gather order (i0,j1) (i1,j1) (i1,j0) (i0,j0).
 *   gatherlod ICD SPV_DIR    (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#include <math.h>

static float lv[3][16];

static float texel(int l, int x, int y)
{
   int s = 4 >> l;
   x = x < 0 ? 0 : x >= s ? s - 1 : x;
   y = y < 0 ? 0 : y >= s ? s - 1 : y;
   return lv[l][y * s + x];
}

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   for (int k = 0; k < 16; k++) lv[0][k] = k;
   for (int k = 0; k < 4; k++) lv[1][k] = 100 + k;
   lv[2][0] = 200;

   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
      .format = VK_FORMAT_R32_SFLOAT, .extent = { 4, 4, 1 }, .mipLevels = 3, .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
   VkImage img; VKR(t.vkCreateImage(t.dev, &ici, NULL, &img));
   VkMemoryRequirements mr; t.vkGetImageMemoryRequirements(t.dev, img, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
                                .memoryTypeIndex = vkt_memtype(&t, mr.memoryTypeBits, 0) };
   VkDeviceMemory mem; VKR(t.vkAllocateMemory(t.dev, &mai, NULL, &mem));
   VKR(t.vkBindImageMemory(t.dev, img, mem, 0));
   VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img,
      .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = VK_FORMAT_R32_SFLOAT,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 3, 0, 1 } };
   VkImageView view; VKR(t.vkCreateImageView(t.dev, &vci, NULL, &view));
   struct vkt_buf up = vkt_buffer(&t, 96, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   memcpy(up.map, lv[0], 64); memcpy((char *)up.map + 64, lv[1], 16); memcpy((char *)up.map + 80, lv[2], 4);
   VkCommandBuffer cb = vkt_begin(&t);
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = img, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 3, 0, 1 } };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   VkBufferImageCopy c[3] = {
      { .bufferOffset = 0, .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { 4, 4, 1 } },
      { .bufferOffset = 64, .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 1, 0, 1 }, .imageExtent = { 2, 2, 1 } },
      { .bufferOffset = 80, .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 2, 0, 1 }, .imageExtent = { 1, 1, 1 } } };
   t.vkCmdCopyBufferToImage(cb, up.b, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 3, c);
   ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
   ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; ib.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   vkt_submit(&t, cb);

   VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
      .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 2 };
   VkSampler smp; VKR(t.vkCreateSampler(t.dev, &sci, NULL, &smp));
   VkDescriptorSetLayoutBinding b[2] = {
      { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = b };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                 .module = vkt_shader(&t, "gatherlod.comp"), .pName = "main" } };
   VkPipeline p; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &p));
   checks++;
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   struct vkt_buf out = vkt_buffer(&t, 16 * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   VkDescriptorImageInfo ii = { smp, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
   VkDescriptorBufferInfo obi = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w[2] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &obi } };
   t.vkUpdateDescriptorSets(t.dev, 2, w, 0, NULL);
   cb = vkt_begin(&t);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
   t.vkCmdDispatch(cb, 1, 1, 1);
   vkt_submit(&t, cb);
   checks++;

   if (t.gpu) {
      const float *o = out.map;
      for (int i = 0; i < 16; i++) {
         int pt = i % 4, l = i / 4 < 3 ? i / 4 : 0;
         float u = 0.1f + 0.27f * pt, v = 0.15f + 0.23f * pt;
         int s = 4 >> l;
         int i0 = (int)floorf(u * s - 0.5f), j0 = (int)floorf(v * s - 0.5f);
         float e[4] = { texel(l, i0, j0 + 1), texel(l, i0 + 1, j0 + 1), texel(l, i0 + 1, j0), texel(l, i0, j0) };
         int ok = 1;
         for (int k = 0; k < 4; k++) ok &= o[i * 4 + k] == e[k];
         checks++;
         printf("GATHER point %d level %s: (%g %g %g %g) expected (%g %g %g %g)%s\n", pt,
                i / 4 < 3 ? (const char[][2]){ "0", "1", "2" }[i / 4] : "-", o[i * 4], o[i * 4 + 1], o[i * 4 + 2],
                o[i * 4 + 3], e[0], e[1], e[2], e[3], ok ? "" : "  <-- differs");
         /* level 0 and no level must match (that is plain gather); levels 1-2 are the question */
         if (!ok && l == 0) VKT_CHECK(0, "plain gather point %d wrong", pt);
      }
   }
   return vkt_done(&t, "gatherlod", checks);
}

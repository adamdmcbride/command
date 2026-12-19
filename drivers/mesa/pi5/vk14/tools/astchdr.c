/* textureCompressionASTC_HDR: two 8x4 VK_FORMAT_ASTC_4x4_SFLOAT_BLOCK images
 * of two HDR void-extent blocks each (constant FP16 colours above 1.0).
 * Image A gets its blocks by vkCmdCopyBufferToImage, image B by
 * vkCmdCopyImage from a 2x1 R32G32B32A32_UINT image. A compute shader
 * fetches texels of both through the SFLOAT views (the decoded twins).
 *   astchdr ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"

/* HDR void-extent block: mode 0x1FC, HDR bit 9, reserved bits 10-11 set,
 * no extent (bits 12-63 set), then R, G, B, A as FP16. */
static void void_extent(uint32_t *w, uint16_t r, uint16_t g, uint16_t b, uint16_t a)
{
   const uint64_t lo = 0xfffffffffffffdfcull, hi = r | (uint64_t)g << 16 | (uint64_t)b << 32 | (uint64_t)a << 48;
   w[0] = (uint32_t)lo; w[1] = (uint32_t)(lo >> 32); w[2] = (uint32_t)hi; w[3] = (uint32_t)(hi >> 32);
}

static VkImage make_image(struct vkt *t, VkFormat f, uint32_t w, uint32_t h, VkImageUsageFlags usage, VkImageView *view)
{
   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = f,
      .extent = { w, h, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage };
   VkImage img; VKR(t->vkCreateImage(t->dev, &ici, NULL, &img));
   VkMemoryRequirements mr; t->vkGetImageMemoryRequirements(t->dev, img, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
                                .memoryTypeIndex = vkt_memtype(t, mr.memoryTypeBits, 0) };
   VkDeviceMemory mem; VKR(t->vkAllocateMemory(t->dev, &mai, NULL, &mem));
   VKR(t->vkBindImageMemory(t->dev, img, mem, 0));
   if (view) {
      VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
         .format = f, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
      VKR(t->vkCreateImageView(t->dev, &vci, NULL, view));
   }
   return img;
}

static void layout(struct vkt *t, VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to,
                   VkAccessFlags src, VkAccessFlags dst, VkPipelineStageFlags ss, VkPipelineStageFlags ds)
{
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = src, .dstAccessMask = dst,
      .oldLayout = from, .newLayout = to, .image = img, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
   t->vkCmdPipelineBarrier(cb, ss, ds, 0, 0, NULL, 0, NULL, 1, &ib);
}

static uint16_t h16(float f)
{
   /* the colours used are exact in FP16 */
   union { float f; uint32_t u; } v = { f };
   return (uint16_t)(((v.u >> 16) & 0x8000) | ((((v.u >> 23) & 0xff) - 112) << 10) | ((v.u >> 13) & 0x3ff));
}

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceTextureCompressionASTCHDRFeatures hf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXTURE_COMPRESSION_ASTC_HDR_FEATURES,
                                                            .textureCompressionASTC_HDR = VK_TRUE };
   vkt_init(&t, argc, argv, &hf, NULL, 0);
   int checks = 0;
   const VkFormat F = VK_FORMAT_ASTC_4x4_SFLOAT_BLOCK;

   VkFormatProperties fp; t.vkGetPhysicalDeviceFormatProperties(t.pd, F, &fp);
   checks++;
   const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_BLIT_SRC_BIT |
                                     VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
   VKT_CHECK((fp.optimalTilingFeatures & need) == need, "ASTC_4x4_SFLOAT optimal features 0x%x", fp.optimalTilingFeatures);

   const float col[4][4] = { { 2.0f, 0.5f, 8.0f, 1.0f }, { 16.0f, 3.0f, 0.25f, 0.75f },
                             { 4.0f, 64.0f, 1.5f, 1.0f }, { 0.125f, 6.0f, 32.0f, 0.5f } };
   struct vkt_buf src = vkt_buffer(&t, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   for (int k = 0; k < 4; k++)
      void_extent((uint32_t *)src.map + 4 * k, h16(col[k][0]), h16(col[k][1]), h16(col[k][2]), h16(col[k][3]));

   const VkImageUsageFlags u = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
   VkImageView va, vb;
   VkImage ia = make_image(&t, F, 8, 4, u, &va);
   VkImage ib = make_image(&t, F, 8, 4, u, &vb);
   VkImage iu = make_image(&t, VK_FORMAT_R32G32B32A32_UINT, 2, 1,
                           VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, NULL);
   checks++;

   struct vkt_buf out = vkt_buffer(&t, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(out.map, 0, 64);
   VkDescriptorSetLayoutBinding b[3] = {
      { 0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 3, .pBindings = b };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                 .module = vkt_shader(&t, "astchdr.comp"), .pName = "main" } };
   VkPipeline cp; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp));
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 2 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp,
                                        .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet set; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &set));
   VkDescriptorImageInfo ii[2] = { { VK_NULL_HANDLE, va, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                                   { VK_NULL_HANDLE, vb, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL } };
   VkDescriptorBufferInfo obi = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet ws[2] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 2,
        .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = ii },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 2, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &obi } };
   t.vkUpdateDescriptorSets(t.dev, 2, ws, 0, NULL);

   VkCommandBuffer cb = vkt_begin(&t);
   const VkPipelineStageFlags TR = VK_PIPELINE_STAGE_TRANSFER_BIT, CS = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
   layout(&t, cb, ia, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, TR, TR);
   layout(&t, cb, ib, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, TR, TR);
   layout(&t, cb, iu, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, TR, TR);
   VkBufferImageCopy ra = { .bufferOffset = 0, .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { 8, 4, 1 } };
   t.vkCmdCopyBufferToImage(cb, src.b, ia, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ra);
   VkBufferImageCopy ru = { .bufferOffset = 32, .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { 2, 1, 1 } };
   t.vkCmdCopyBufferToImage(cb, src.b, iu, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ru);
   layout(&t, cb, iu, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
          VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, TR, TR);
   VkImageCopy rc = { .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                      .extent = { 2, 1, 1 } };
   t.vkCmdCopyImage(cb, iu, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, ib, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rc);
   layout(&t, cb, ia, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
          VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, TR, CS);
   layout(&t, cb, ib, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
          VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, TR, CS);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set, 0, NULL);
   t.vkCmdDispatch(cb, 1, 1, 1);
   vkt_submit(&t, cb);
   checks++;

   if (t.gpu) {
      /* texel (1,1) and (6,3) of A: blocks 0 and 1; (0,2) and (7,0) of B: blocks 2 and 3 */
      const float *o = out.map;
      for (int k = 0; k < 4; k++)
         for (int c = 0; c < 4; c++) {
            checks++;
            VKT_CHECK(o[k * 4 + c] == col[k][c], "texel %d comp %d = %g expected %g", k, c, o[k * 4 + c], col[k][c]);
         }
   } else {
      printf("RECORDED astchdr (no GPU: values not checked)\n");
   }
   return vkt_done(&t, "astchdr", checks);
}

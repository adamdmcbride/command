/* Batch 1 images: VK_EXT_4444_formats formatA4B4G4R4 sampling (texelFetch of uploaded
 * texels) and VK_KHR_load_store_op_none (LOAD_OP_NONE keeps a fast-cleared and a
 * slow-cleared attachment).   b1img ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
static VkImage mkimg(struct vkt *t, VkFormat f, uint32_t w, uint32_t h, VkImageUsageFlags u, VkDeviceMemory *m)
{
   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = f,
      .extent = { w, h, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = 1, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = u };
   VkImage img; VKR(t->vkCreateImage(t->dev, &ici, NULL, &img));
   VkMemoryRequirements mr; t->vkGetImageMemoryRequirements(t->dev, img, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = vkt_memtype(t, mr.memoryTypeBits, 0) };
   VKR(t->vkAllocateMemory(t->dev, &mai, NULL, m)); VKR(t->vkBindImageMemory(t->dev, img, *m, 0));
   return img;
}
static void barrier(struct vkt *t, VkCommandBuffer cb, VkImage img, VkImageLayout a, VkImageLayout b)
{
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .oldLayout = a, .newLayout = b, .image = img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .subresourceRange = { 1, 0, 1, 0, 1 } };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
}
static int a4b4(struct vkt *t)
{
   int checks = 0;
   VkFormatProperties fp; t->vkGetPhysicalDeviceFormatProperties(t->pd, VK_FORMAT_A4B4G4R4_UNORM_PACK16, &fp);
   checks++; VKT_CHECK(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT, "A4B4G4R4 not sampleable: %x", fp.optimalTilingFeatures);
   VkDeviceMemory m; VkImage img = mkimg(t, VK_FORMAT_A4B4G4R4_UNORM_PACK16, 4, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &m);
   struct vkt_buf up = vkt_buffer(t, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   uint16_t px[4] = { 0x4321, 0xF0A5, 0x0F00, 0x8000 };
   memcpy(up.map, px, 8);
   struct vkt_buf out = vkt_buffer(t, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   VkCommandBuffer cb = vkt_begin(t);
   barrier(t, cb, img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
   VkBufferImageCopy r = { .imageSubresource = { 1, 0, 0, 1 }, .imageExtent = { 4, 1, 1 } };
   t->vkCmdCopyBufferToImage(cb, up.b, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
   barrier(t, cb, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
   vkt_submit(t, cb);
   VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = VK_FORMAT_A4B4G4R4_UNORM_PACK16, .subresourceRange = { 1, 0, 1, 0, 1 } };
   VkImageView view; VKR(t->vkCreateImageView(t->dev, &vci, NULL, &view));
   VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
   VkSampler s; VKR(t->vkCreateSampler(t->dev, &sci, NULL, &s));
   VkDescriptorType types[2] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER };
   VkDescriptorSetLayoutBinding bd[2] = { { 0, types[0], 1, VK_SHADER_STAGE_ALL, NULL }, { 1, types[1], 1, VK_SHADER_STAGE_ALL, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = bd };
   VkDescriptorSetLayout dsl; VKR(t->vkCreateDescriptorSetLayout(t->dev, &lci, NULL, &dsl));
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
   VkPipelineLayout pl; VKR(t->vkCreatePipelineLayout(t->dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(t, "a4b4.comp"), .pName = "main" } };
   VkPipeline p; VKR(t->vkCreateComputePipelines(t->dev, VK_NULL_HANDLE, 1, &cci, NULL, &p));
   VkDescriptorPoolSize ps[2] = { { types[0], 1 }, { types[1], 1 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t->vkCreateDescriptorPool(t->dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t->vkAllocateDescriptorSets(t->dev, &dsai, &ds));
   VkDescriptorImageInfo ii = { s, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
   VkDescriptorBufferInfo bi = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w[2] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1, .descriptorType = types[0], .pImageInfo = &ii },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = 1, .descriptorType = types[1], .pBufferInfo = &bi } };
   t->vkUpdateDescriptorSets(t->dev, 2, w, 0, NULL);
   cb = vkt_begin(t);
   t->vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p);
   t->vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
   t->vkCmdDispatch(cb, 1, 1, 1);
   vkt_submit(t, cb);
   if (t->gpu) {
      float *o = out.map;
      for (int i = 0; i < 4; i++) {
         float want[4] = { (px[i] & 15) / 15.0f, ((px[i] >> 4) & 15) / 15.0f, ((px[i] >> 8) & 15) / 15.0f, (px[i] >> 12) / 15.0f };
         for (int c = 0; c < 4; c++) {
            checks++;
            float d = o[i * 4 + c] - want[c];
            VKT_CHECK(d < 0.002f && d > -0.002f, "A4B4G4R4 texel %d comp %d: %g want %g", i, c, o[i * 4 + c], want[c]);
         }
      }
   }
   return checks;
}
/* clear in pass 1, then a LOAD_OP_NONE pass with no draws, then read back */
static int loadnone(struct vkt *t, const float *clr)
{
   int checks = 0;
   struct vkt_target tg = vkt_target(t, 64, 64, VK_FORMAT_R8G8B8A8_UNORM, 4);
   VkCommandBuffer cb = vkt_begin(t);
   VkClearColorValue cv = { .float32 = { clr[0], clr[1], clr[2], clr[3] } };
   vkt_begin_render(t, cb, &tg, &cv);
   t->vkCmdEndRendering(cb);
   barrier(t, cb, tg.img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
   VkRenderingAttachmentInfo ca = { .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = tg.view,
      .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .loadOp = VK_ATTACHMENT_LOAD_OP_NONE_KHR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE };
   VkRenderingInfo ri = { .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = { { 0, 0 }, { 64, 64 } }, .layerCount = 1,
                          .colorAttachmentCount = 1, .pColorAttachments = &ca };
   t->vkCmdBeginRendering(cb, &ri);
   vkt_end_render(t, cb, &tg);
   vkt_submit(t, cb);
   if (t->gpu) {
      uint8_t *p = tg.rb.map; int bad = 0;
      for (int i = 0; i < 64 * 64; i++)
         for (int c = 0; c < 4; c++) { int want = (int)(clr[c] * 255.0f + 0.5f); int d = p[i * 4 + c] - want; if (d > 1 || d < -1) bad++; }
      checks++;
      VKT_CHECK(!bad, "LOAD_OP_NONE lost the clear (%g,%g,%g,%g): %d bad, first %u %u %u %u", clr[0], clr[1], clr[2], clr[3], bad, p[0], p[1], p[2], p[3]);
   }
   return checks;
}
int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDevice4444FormatsFeaturesEXT f4 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_4444_FORMATS_FEATURES_EXT, .formatA4B4G4R4 = VK_TRUE };
   const char *ext[] = { "VK_EXT_4444_formats", "VK_KHR_load_store_op_none" };
   vkt_init(&t, argc, argv, &f4, ext, 2);
   int checks = a4b4(&t);
   const float fast[4] = { 1, 0, 1, 1 }, slow[4] = { 0.25f, 0.5f, 0.75f, 1 };
   checks += loadnone(&t, fast);
   checks += loadnone(&t, slow);
   return vkt_done(&t, "b1img", checks);
}

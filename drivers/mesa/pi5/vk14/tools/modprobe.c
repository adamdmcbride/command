/* Scanout modifier probe (gamescope's Vulkan scanout path asserted
 * "modifiers.size() > 0" on the Pi). For the DRM scanout formats XR24/AR24
 * (B8G8R8A8), XB24/AB24 (R8G8B8A8), XR30/AR30 (A2R10G10B10), XB30/AB30
 * (A2B10G10R10), unorm and the 8-bit sRGB forms:
 *  - VkDrmFormatModifierPropertiesList(2)EXT must list LINEAR (and UIF) with
 *    COLOR_ATTACHMENT, SAMPLED_IMAGE, TRANSFER_SRC and TRANSFER_DST;
 *  - vkGetPhysicalDeviceImageFormatProperties2 with each listed modifier,
 *    usage COLOR_ATTACHMENT|SAMPLED|TRANSFER_SRC|TRANSFER_DST and external
 *    DMA-BUF must succeed and report the memory importable and exportable.
 *  - then the gamescope scanout image itself: B8G8R8A8_UNORM 2560x1440,
 *    mutable with an sRGB view, STORAGE|SAMPLED|TRANSFER_SRC, modifier list
 *    {LINEAR}, exportable DMA-BUF memory. A compute shader writes a pattern,
 *    a release barrier to VK_QUEUE_FAMILY_FOREIGN_EXT publishes it, and the
 *    mapped linear memory is checked (GPU only); then the CPU writes the
 *    linear memory, an acquire barrier from FOREIGN takes it back, and a copy
 *    to a buffer is checked (GPU only).
 *   modprobe ICD [SPV_DIR]
 */
#include "vkt.h"
#include <unistd.h>
#define MOD_LINEAR 0ull
#define MOD_UIF ((0x07ull << 56) | 6)

static int scanout_image(struct vkt *t)
{
   const uint32_t W = 2560, H = 1440;
   int checks = 0;
   VkFormat views[2] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB };
   uint64_t mods[1] = { MOD_LINEAR };
   VkImageDrmFormatModifierListCreateInfoEXT ml = { .sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT,
                                                    .drmFormatModifierCount = 1, .pDrmFormatModifiers = mods };
   VkExternalMemoryImageCreateInfo ex = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, .pNext = &ml,
                                          .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
   VkImageFormatListCreateInfo fl = { .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, .pNext = &ex,
                                      .viewFormatCount = 2, .pViewFormats = views };
   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = &fl, .flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT,
      .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_B8G8R8A8_UNORM, .extent = { W, H, 1 }, .mipLevels = 1, .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
      .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
   VkImage img;
   VkResult r = t->vkCreateImage(t->dev, &ici, NULL, &img);
   checks++;
   VKT_CHECK(r == VK_SUCCESS, "scanout image create %d", r);
   if (r != VK_SUCCESS) return checks;

   PFN_vkGetImageDrmFormatModifierPropertiesEXT gmod =
      (PFN_vkGetImageDrmFormatModifierPropertiesEXT)t->gipa(t->inst, "vkGetImageDrmFormatModifierPropertiesEXT");
   VkImageDrmFormatModifierPropertiesEXT mp = { .sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_PROPERTIES_EXT };
   VKR(gmod(t->dev, img, &mp));
   PFN_vkGetImageSubresourceLayout gsl = (PFN_vkGetImageSubresourceLayout)t->gipa(t->inst, "vkGetImageSubresourceLayout");
   VkSubresourceLayout sl;
   gsl(t->dev, img, &(VkImageSubresource){ VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT, 0, 0 }, &sl);
   VkMemoryRequirements mr; t->vkGetImageMemoryRequirements(t->dev, img, &mr);
   fprintf(stderr, "SCANOUT modifier 0x%llx offset %llu rowPitch %llu size %llu memsize %llu align %llu\n",
           (unsigned long long)mp.drmFormatModifier, (unsigned long long)sl.offset, (unsigned long long)sl.rowPitch,
           (unsigned long long)sl.size, (unsigned long long)mr.size, (unsigned long long)mr.alignment);
   checks++;
   VKT_CHECK(mp.drmFormatModifier == MOD_LINEAR && sl.rowPitch >= W * 4 && sl.rowPitch % 4 == 0 &&
             mr.size >= sl.offset + sl.rowPitch * H, "scanout layout: modifier 0x%llx pitch %llu size %llu",
             (unsigned long long)mp.drmFormatModifier, (unsigned long long)sl.rowPitch, (unsigned long long)mr.size);

   VkMemoryDedicatedAllocateInfo ded = { .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .image = img };
   VkExportMemoryAllocateInfo exa = { .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, .pNext = &ded,
                                      .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &exa, .allocationSize = mr.size,
                                .memoryTypeIndex = vkt_memtype(t, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) };
   VkDeviceMemory mem; VKR(t->vkAllocateMemory(t->dev, &mai, NULL, &mem));
   VKR(t->vkBindImageMemory(t->dev, img, mem, 0));
   uint8_t *map; VKR(t->vkMapMemory(t->dev, mem, 0, VK_WHOLE_SIZE, 0, (void **)&map));
   memset(map, 0x5a, mr.size);
   if (t->gpu) {
      PFN_vkGetMemoryFdKHR gfd = (PFN_vkGetMemoryFdKHR)t->gipa(t->inst, "vkGetMemoryFdKHR");
      int fd = -1;
      VkResult fr = gfd(t->dev, &(VkMemoryGetFdInfoKHR){ .sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR, .memory = mem,
                                                       .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT }, &fd);
      checks++;
      VKT_CHECK(fr == VK_SUCCESS && fd >= 0, "dma-buf export %d fd %d", fr, fd);
      if (fd >= 0) close(fd);
   }

   /* compute pattern -> release to FOREIGN */
   VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = VK_FORMAT_B8G8R8A8_UNORM, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
   VkImageView view; VKR(t->vkCreateImageView(t->dev, &vci, NULL, &view));
   VkDescriptorSetLayoutBinding b = { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &b };
   VkDescriptorSetLayout dsl; VKR(t->vkCreateDescriptorSetLayout(t->dev, &lci, NULL, &dsl));
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
   VkPipelineLayout pl; VKR(t->vkCreatePipelineLayout(t->dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                 .module = vkt_shader(t, "linmod.comp"), .pName = "main" } };
   VkPipeline p; VKR(t->vkCreateComputePipelines(t->dev, VK_NULL_HANDLE, 1, &cci, NULL, &p));
   VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1 };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &ps };
   VkDescriptorPool dp; VKR(t->vkCreateDescriptorPool(t->dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t->vkAllocateDescriptorSets(t->dev, &dsai, &ds));
   VkDescriptorImageInfo dii = { VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL };
   VkWriteDescriptorSet w = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1,
                              .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &dii };
   t->vkUpdateDescriptorSets(t->dev, 1, &w, 0, NULL);

   VkImageMemoryBarrier2 ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
      .srcStageMask = VK_PIPELINE_STAGE_2_NONE, .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
      .dstAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = img, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
   VkDependencyInfo di = { .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &ib };
   VkCommandBuffer cb = vkt_begin(t);
   t->vkCmdPipelineBarrier2(cb, &di);
   t->vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p);
   t->vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
   t->vkCmdDispatch(cb, W / 8, H / 8, 1);
   /* release: as gamescope's export barrier */
   ib.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; ib.srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT;
   ib.dstStageMask = VK_PIPELINE_STAGE_2_NONE; ib.dstAccessMask = 0;
   ib.oldLayout = VK_IMAGE_LAYOUT_GENERAL; ib.newLayout = VK_IMAGE_LAYOUT_GENERAL;
   ib.srcQueueFamilyIndex = 0; ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_FOREIGN_EXT;
   t->vkCmdPipelineBarrier2(cb, &di);
   vkt_submit(t, cb);
   if (t->gpu) {
      uint32_t bad = 0, first = 0;
      for (uint32_t y = 0; y < H; y++)
         for (uint32_t x = 0; x < W; x++) {
            uint32_t v; memcpy(&v, map + sl.offset + y * sl.rowPitch + x * 4, 4);
            uint32_t e = 0xff000000u | (x & 255) << 16 | (y & 255) << 8 | ((x ^ y) & 255);
            if (v != e && !bad++) first = y * W + x;
         }
      checks++;
      VKT_CHECK(!bad, "release to FOREIGN: %u of %u linear pixels wrong, first at %u", bad, W * H, first);
   }

   /* CPU writes the linear memory -> acquire from FOREIGN -> copy to a buffer */
   for (uint32_t y = 0; y < H; y++)
      for (uint32_t x = 0; x < W; x++) {
         uint32_t v = 0x80000000u | (x * 7 + y * 13) & 0xffffff;
         memcpy(map + sl.offset + y * sl.rowPitch + x * 4, &v, 4);
      }
   struct vkt_buf rb = vkt_buffer(t, (VkDeviceSize)W * H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   cb = vkt_begin(t);
   ib.srcStageMask = VK_PIPELINE_STAGE_2_NONE; ib.srcAccessMask = 0;
   ib.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT; ib.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
   ib.oldLayout = VK_IMAGE_LAYOUT_GENERAL; ib.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   ib.srcQueueFamilyIndex = VK_QUEUE_FAMILY_FOREIGN_EXT; ib.dstQueueFamilyIndex = 0;
   t->vkCmdPipelineBarrier2(cb, &di);
   VkBufferImageCopy reg = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { W, H, 1 } };
   t->vkCmdCopyImageToBuffer(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb.b, 1, &reg);
   vkt_submit(t, cb);
   if (t->gpu) {
      uint32_t bad = 0, first = 0;
      const uint32_t *o = rb.map;
      for (uint32_t i = 0; i < W * H; i++) {
         uint32_t x = i % W, y = i / W;
         if (o[i] != (0x80000000u | ((x * 7 + y * 13) & 0xffffff)) && !bad++) first = i;
      }
      checks++;
      VKT_CHECK(!bad, "acquire from FOREIGN: %u of %u pixels wrong, first at %u", bad, W * H, first);
   }
   return checks;
}

int main(int argc, char **argv)
{
   struct vkt t;
   const char *exts[] = { "VK_EXT_image_drm_format_modifier", "VK_KHR_external_memory_fd", "VK_EXT_external_memory_dma_buf", "VK_EXT_queue_family_foreign" };
   vkt_init(&t, argc, argv, NULL, exts, 4);
   PFN_vkGetPhysicalDeviceFormatProperties2 fp2 =
      (PFN_vkGetPhysicalDeviceFormatProperties2)t.gipa(t.inst, "vkGetPhysicalDeviceFormatProperties2");
   PFN_vkGetPhysicalDeviceImageFormatProperties2 ifp2 =
      (PFN_vkGetPhysicalDeviceImageFormatProperties2)t.gipa(t.inst, "vkGetPhysicalDeviceImageFormatProperties2");
   static const struct { const char *drm; VkFormat f; } fmts[] = {
      { "XR24/AR24", VK_FORMAT_B8G8R8A8_UNORM }, { "XR24/AR24 srgb", VK_FORMAT_B8G8R8A8_SRGB },
      { "XB24/AB24", VK_FORMAT_R8G8B8A8_UNORM }, { "XB24/AB24 srgb", VK_FORMAT_R8G8B8A8_SRGB },
      { "XR30/AR30", VK_FORMAT_A2R10G10B10_UNORM_PACK32 }, { "XB30/AB30", VK_FORMAT_A2B10G10R10_UNORM_PACK32 },
   };
   const VkFormatFeatureFlags2 need = VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT |
                                      VK_FORMAT_FEATURE_2_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_2_TRANSFER_DST_BIT;
   int checks = 0;
   for (unsigned i = 0; i < sizeof(fmts) / sizeof(fmts[0]); i++) {
      VkDrmFormatModifierProperties2EXT mp2[8];
      VkDrmFormatModifierPropertiesList2EXT l2 = { .sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_2_EXT,
                                                   .drmFormatModifierCount = 8, .pDrmFormatModifierProperties = mp2 };
      VkDrmFormatModifierPropertiesEXT mp1[8];
      VkDrmFormatModifierPropertiesListEXT l1 = { .sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT, .pNext = &l2,
                                                  .drmFormatModifierCount = 8, .pDrmFormatModifierProperties = mp1 };
      VkFormatProperties2 p = { .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, .pNext = &l1 };
      fp2(t.pd, fmts[i].f, &p);
      int linear = 0;
      checks++;
      VKT_CHECK(l1.drmFormatModifierCount == l2.drmFormatModifierCount, "%s: list counts %u vs %u", fmts[i].drm,
                l1.drmFormatModifierCount, l2.drmFormatModifierCount);
      for (uint32_t m = 0; m < l2.drmFormatModifierCount; m++) {
         uint64_t mod = mp2[m].drmFormatModifier;
         VkFormatFeatureFlags2 ff = mp2[m].drmFormatModifierTilingFeatures;
         const char *name = mod == MOD_LINEAR ? "LINEAR" : mod == MOD_UIF ? "UIF" : "other";
         fprintf(stderr, "MOD %-15s format %3d %-6s planes %u features 0x%llx%s\n", fmts[i].drm, fmts[i].f, name,
                mp2[m].drmFormatModifierPlaneCount, (unsigned long long)ff, (ff & need) == need ? "" : " MISSING-NEEDED");
         if (mod == MOD_LINEAR) linear = 1;
         checks++;
         VKT_CHECK((ff & need) == need, "%s %s: features 0x%llx lack 0x%llx", fmts[i].drm, name,
                   (unsigned long long)ff, (unsigned long long)(need & ~ff));
         VkPhysicalDeviceImageDrmFormatModifierInfoEXT mi = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT,
            .drmFormatModifier = mod, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
         VkPhysicalDeviceExternalImageFormatInfo ei = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
            .pNext = &mi, .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
         VkPhysicalDeviceImageFormatInfo2 ii = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2, .pNext = &ei,
            .format = fmts[i].f, .type = VK_IMAGE_TYPE_2D, .tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
         VkExternalImageFormatProperties ep = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES };
         VkImageFormatProperties2 ip = { .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, .pNext = &ep };
         VkResult r = ifp2(t.pd, &ii, &ip);
         VkExternalMemoryFeatureFlags emf = ep.externalMemoryProperties.externalMemoryFeatures;
         fprintf(stderr, "IFP %-15s %-6s result %d max %ux%u layers %u external 0x%x\n", fmts[i].drm, name, r,
                ip.imageFormatProperties.maxExtent.width, ip.imageFormatProperties.maxExtent.height,
                ip.imageFormatProperties.maxArrayLayers, emf);
         checks++;
         VKT_CHECK(r == VK_SUCCESS && ip.imageFormatProperties.maxExtent.width >= 2560 &&
                   ip.imageFormatProperties.maxExtent.height >= 1440 &&
                   (emf & (VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT | VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT)) ==
                   (VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT | VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT),
                   "%s %s: image format properties result %d, external features 0x%x", fmts[i].drm, name, r, emf);
      }
      checks++;
      VKT_CHECK(linear, "%s: DRM_FORMAT_MOD_LINEAR not listed (%u modifiers)", fmts[i].drm, l2.drmFormatModifierCount);
   }
   checks += scanout_image(&t);
   return vkt_done(&t, "modprobe", checks);
}

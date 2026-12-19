/* Android Baseline 2022 linear-tiling copies: for every format the profile
 * lists, a linear image takes buffer -> image -> buffer copies unchanged.
 *   lincopy ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"

struct fmt { VkFormat f; uint32_t bw, bh, bytes; const char *name; };
#define F(x, bw, bh, b) { VK_FORMAT_##x, bw, bh, b, #x }
static const struct fmt fmts[] = {
   F(R8_SNORM, 1, 1, 1), F(R8G8_SNORM, 1, 1, 2), F(R8G8B8A8_SNORM, 1, 1, 4), F(A8B8G8R8_SNORM_PACK32, 1, 1, 4),
   F(E5B9G9R9_UFLOAT_PACK32, 1, 1, 4),
   F(ETC2_R8G8B8_UNORM_BLOCK, 4, 4, 8), F(ETC2_R8G8B8_SRGB_BLOCK, 4, 4, 8), F(ETC2_R8G8B8A1_UNORM_BLOCK, 4, 4, 8),
   F(ETC2_R8G8B8A1_SRGB_BLOCK, 4, 4, 8), F(ETC2_R8G8B8A8_UNORM_BLOCK, 4, 4, 16), F(ETC2_R8G8B8A8_SRGB_BLOCK, 4, 4, 16),
   F(EAC_R11_UNORM_BLOCK, 4, 4, 8), F(EAC_R11_SNORM_BLOCK, 4, 4, 8), F(EAC_R11G11_UNORM_BLOCK, 4, 4, 16),
   F(EAC_R11G11_SNORM_BLOCK, 4, 4, 16),
   F(ASTC_4x4_UNORM_BLOCK, 4, 4, 16), F(ASTC_4x4_SRGB_BLOCK, 4, 4, 16), F(ASTC_5x4_UNORM_BLOCK, 5, 4, 16),
   F(ASTC_5x4_SRGB_BLOCK, 5, 4, 16), F(ASTC_5x5_UNORM_BLOCK, 5, 5, 16), F(ASTC_5x5_SRGB_BLOCK, 5, 5, 16),
   F(ASTC_6x5_UNORM_BLOCK, 6, 5, 16), F(ASTC_6x5_SRGB_BLOCK, 6, 5, 16), F(ASTC_6x6_UNORM_BLOCK, 6, 6, 16),
   F(ASTC_6x6_SRGB_BLOCK, 6, 6, 16), F(ASTC_8x5_UNORM_BLOCK, 8, 5, 16), F(ASTC_8x5_SRGB_BLOCK, 8, 5, 16),
   F(ASTC_8x6_UNORM_BLOCK, 8, 6, 16), F(ASTC_8x6_SRGB_BLOCK, 8, 6, 16), F(ASTC_8x8_UNORM_BLOCK, 8, 8, 16),
   F(ASTC_8x8_SRGB_BLOCK, 8, 8, 16), F(ASTC_10x5_UNORM_BLOCK, 10, 5, 16), F(ASTC_10x5_SRGB_BLOCK, 10, 5, 16),
   F(ASTC_10x6_UNORM_BLOCK, 10, 6, 16), F(ASTC_10x6_SRGB_BLOCK, 10, 6, 16), F(ASTC_10x8_UNORM_BLOCK, 10, 8, 16),
   F(ASTC_10x8_SRGB_BLOCK, 10, 8, 16), F(ASTC_10x10_UNORM_BLOCK, 10, 10, 16), F(ASTC_10x10_SRGB_BLOCK, 10, 10, 16),
   F(ASTC_12x10_UNORM_BLOCK, 12, 10, 16), F(ASTC_12x10_SRGB_BLOCK, 12, 10, 16), F(ASTC_12x12_UNORM_BLOCK, 12, 12, 16),
   F(ASTC_12x12_SRGB_BLOCK, 12, 12, 16),
};

static void barrier(struct vkt *t, VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to,
                    VkAccessFlags src, VkAccessFlags dst)
{
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = src, .dstAccessMask = dst,
      .oldLayout = from, .newLayout = to, .image = img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
}

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   for (unsigned i = 0; i < sizeof(fmts) / sizeof(fmts[0]); i++) {
      const struct fmt *f = &fmts[i];
      VkFormatProperties fp; t.vkGetPhysicalDeviceFormatProperties(t.pd, f->f, &fp);
      const VkFormatFeatureFlags want = VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
      checks++;
      VKT_CHECK((fp.linearTilingFeatures & want) == want, "%s linear features %x", f->name, fp.linearTilingFeatures);
      if ((fp.linearTilingFeatures & want) != want)
         continue;
      /* 3 x 2 blocks, the last column partial */
      const uint32_t w = 3 * f->bw - (f->bw > 1), h = 2 * f->bh;
      const uint32_t size = 3 * 2 * f->bytes;
      VkImageFormatProperties ifp;
      checks++;
      VkResult r = t.vkGetPhysicalDeviceImageFormatProperties(t.pd, f->f, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_LINEAR,
         VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &ifp);
      VKT_CHECK(r == VK_SUCCESS, "%s linear image format properties %d", f->name, r);
      if (r) continue;
      VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = f->f,
         .extent = { w, h, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
         .tiling = VK_IMAGE_TILING_LINEAR, .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
      VkImage img; VKR(t.vkCreateImage(t.dev, &ici, NULL, &img));
      VkMemoryRequirements mr; t.vkGetImageMemoryRequirements(t.dev, img, &mr);
      VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
                                   .memoryTypeIndex = vkt_memtype(&t, mr.memoryTypeBits, 0) };
      VkDeviceMemory mem; VKR(t.vkAllocateMemory(t.dev, &mai, NULL, &mem));
      VKR(t.vkBindImageMemory(t.dev, img, mem, 0));
      struct vkt_buf src = vkt_buffer(&t, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
      struct vkt_buf dst = vkt_buffer(&t, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
      for (uint32_t k = 0; k < size; k++) {
         ((uint8_t *)src.map)[k] = (uint8_t)(k * 37 + i * 11 + 1);
         ((uint8_t *)dst.map)[k] = 0xcd;
      }
      VkCommandBuffer cb = vkt_begin(&t);
      barrier(&t, cb, img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
      VkBufferImageCopy c = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { w, h, 1 } };
      t.vkCmdCopyBufferToImage(cb, src.b, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
      barrier(&t, cb, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
              VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
      t.vkCmdCopyImageToBuffer(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst.b, 1, &c);
      VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                             .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
      vkt_submit(&t, cb);
      checks++;
      if (t.gpu)
         VKT_CHECK(!memcmp(src.map, dst.map, size), "%s round trip differs (first bytes %02x %02x vs %02x %02x)", f->name,
                   ((uint8_t *)dst.map)[0], ((uint8_t *)dst.map)[1], ((uint8_t *)src.map)[0], ((uint8_t *)src.map)[1]);
   }
   return vkt_done(&t, "lincopy", checks);
}

/* m2i: VK_KHR_copy_memory_indirect memory -> image (vkCmdCopyMemoryToImageIndirectKHR).
 * A 32x32 R8G8B8A8_UINT image cleared to 0xaa, two indirect regions written from a pattern buffer
 * (one with bufferRowLength 20 at offset (4,2) 16x8, one tight at (24,20) 8x8), read back with
 * vkCmdCopyImageToBuffer: every texel inside a region must hold its source value, every texel
 * outside must keep the clear colour. Then the same on a 2-layer array image, layer 1 only. */
#include "vkt.h"

static uint8_t patb(uint32_t i) { return (uint8_t)(i * 7u + (i >> 8) * 13u + 1u); }

/* B bytes per texel; every byte of the texel is compared (bit-exact copy). */
static int run(struct vkt *t, VkFormat fmt, uint32_t B, VkImageAspectFlags aspect, uint32_t layers, uint32_t layer)
{
   int checks = 0; const uint32_t W = 32, H = 32;
   VkFormatProperties fp; t->vkGetPhysicalDeviceFormatProperties(t->pd, fmt, &fp);
   if (!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_DST_BIT)) { printf("SKIP fmt %d\n", fmt); return 0; }
   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
      .format = fmt, .extent = { W, H, 1 }, .mipLevels = 1, .arrayLayers = layers,
      .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
   VkImage img; VKR(t->vkCreateImage(t->dev, &ici, NULL, &img));
   VkMemoryRequirements mr; t->vkGetImageMemoryRequirements(t->dev, img, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
                                .memoryTypeIndex = vkt_memtype(t, mr.memoryTypeBits, 0) };
   VkDeviceMemory im; VKR(t->vkAllocateMemory(t->dev, &mai, NULL, &im)); VKR(t->vkBindImageMemory(t->dev, img, im, 0));

   struct vkt_buf src = vkt_buffer_bda(t, 4096 * 16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   for (uint32_t i = 0; i < 4096 * 16; i++) ((uint8_t *)src.map)[i] = patb(i);
   struct vkt_buf cmds = vkt_buffer_bda(t, 2 * 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   const uint64_t sa = vkt_bda(t, &src);
   VkCopyMemoryToImageIndirectCommandKHR c[2] = {
      { .srcAddress = sa, .bufferRowLength = 20, .bufferImageHeight = 0,
        .imageSubresource = { aspect, 0, layer, 1 }, .imageOffset = { 4, 2, 0 }, .imageExtent = { 16, 8, 1 } },
      { .srcAddress = sa + B * 1000, .bufferRowLength = 0, .bufferImageHeight = 0,
        .imageSubresource = { aspect, 0, layer, 1 }, .imageOffset = { 24, 20, 0 }, .imageExtent = { 8, 8, 1 } } };
   for (int k = 0; k < 2; k++) memcpy((char *)cmds.map + 64 * k, &c[k], sizeof(c[k]));
   VkImageSubresourceLayers subs[2] = { c[0].imageSubresource, c[1].imageSubresource };
   struct vkt_buf rb = vkt_buffer(t, (VkDeviceSize)W * H * B * layers, VK_BUFFER_USAGE_TRANSFER_DST_BIT);

   VkCommandBuffer cb = vkt_begin(t);
   VkImageMemoryBarrier b0 = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .image = img,
      .subresourceRange = { aspect, 0, 1, 0, layers } };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b0);
   /* fill with 0xaa bytes through a buffer copy (works for depth too) */
   struct vkt_buf fill = vkt_buffer(t, (VkDeviceSize)W * H * B * layers, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   memset(fill.map, 0xaa, fill.size);
   VkBufferImageCopy fc = { .imageSubresource = { aspect, 0, 0, layers }, .imageExtent = { W, H, 1 } };
   t->vkCmdCopyBufferToImage(cb, fill.b, img, VK_IMAGE_LAYOUT_GENERAL, 1, &fc);
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   VkCopyMemoryToImageIndirectInfoKHR ii = { .sType = VK_STRUCTURE_TYPE_COPY_MEMORY_TO_IMAGE_INDIRECT_INFO_KHR, .copyCount = 2,
      .copyAddressRange = { vkt_bda(t, &cmds), 128, 64 }, .dstImage = img, .dstImageLayout = VK_IMAGE_LAYOUT_GENERAL,
      .pImageSubresources = subs };
   t->vkCmdCopyMemoryToImageIndirectKHR(cb, &ii);
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   VkBufferImageCopy rc = { .imageSubresource = { aspect, 0, 0, layers }, .imageExtent = { W, H, 1 } };
   t->vkCmdCopyImageToBuffer(cb, img, VK_IMAGE_LAYOUT_GENERAL, rb.b, 1, &rc);
   vkt_submit(t, cb);
   if (!t->gpu) return 1;
   const uint8_t *o = rb.map, *sp = src.map; int bad = 0;
   for (uint32_t l = 0; l < layers; l++) for (uint32_t y = 0; y < H; y++) for (uint32_t x = 0; x < W; x++) {
      const uint8_t *g = o + ((size_t)(l * H + y) * W + x) * B;
      const uint8_t *w = NULL; uint8_t aa[16]; memset(aa, 0xaa, sizeof(aa));
      if (l == layer && x >= 4 && x < 20 && y >= 2 && y < 10) w = sp + ((y - 2) * 20 + (x - 4)) * B;
      else if (l == layer && x >= 24 && y >= 20 && y < 28) w = sp + (1000 + (y - 20) * 8 + (x - 24)) * B;
      else w = aa;
      checks++;
      if (memcmp(g, w, B)) {
         if (bad++ < 6) {
            vkt_fail++;
            printf("FAIL fmt %d layers %u texel (%u,%u,%u): got", fmt, layers, x, y, l);
            for (uint32_t k = 0; k < B; k++) printf(" %02x", g[k]);
            printf(" want"); for (uint32_t k = 0; k < B; k++) printf(" %02x", w[k]); printf("\n");
         } else vkt_fail++;
      }
   }
   printf("m2i fmt=%d B=%u layers=%u layer=%u bad=%d of %u\n", fmt, B, layers, layer, bad, W * H * layers);
   return checks;
}

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceCopyMemoryIndirectFeaturesKHR cmi = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COPY_MEMORY_INDIRECT_FEATURES_KHR };
   const char *ext[] = { "VK_KHR_copy_memory_indirect" };
   vkt_init(&t, argc, argv, &cmi, ext, 1);
   if (!cmi.indirectMemoryToImageCopy) { printf("SKIP indirectMemoryToImageCopy not supported\n"); return 0; }
   const VkImageAspectFlags C = VK_IMAGE_ASPECT_COLOR_BIT;
   int checks = run(&t, VK_FORMAT_R8G8B8A8_UINT, 4, C, 1, 0);
   checks += run(&t, VK_FORMAT_R8G8B8A8_UINT, 4, C, 2, 1);
   checks += run(&t, VK_FORMAT_A1R5G5B5_UNORM_PACK16, 2, C, 1, 0);
   checks += run(&t, VK_FORMAT_R8G8B8A8_SRGB, 4, C, 1, 0);
   checks += run(&t, VK_FORMAT_R32G32B32_SFLOAT, 12, C, 1, 0);
   checks += run(&t, VK_FORMAT_R32G32B32A32_SFLOAT, 16, C, 1, 0);
   checks += run(&t, VK_FORMAT_D16_UNORM, 2, VK_IMAGE_ASPECT_DEPTH_BIT, 1, 0);
   return vkt_done(&t, "m2i", checks);
}

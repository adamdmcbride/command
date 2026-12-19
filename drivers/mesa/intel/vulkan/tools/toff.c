/* VK_KHR_maintenance8 on Haswell.
 *  - runtime (non-constant) texel offsets: compute textureLodOffset on mips 0-3 with a divergent
 *    and a uniform offset, textureGradOffset, texelFetchOffset; vertex shader (vec4 path)
 *    textureLodOffset divergent and uniform; fragment implicit-LOD textureOffset at LOD 0 and
 *    LOD 2 with per-pixel offsets. A 16x16 RGBA8_UINT texture with 5 mips stores (x, y, mip, 7)
 *    in every texel; REPEAT wrap; each result must be texel (coord + offset) mod size.
 *  - depth/stencil <-> color copies: D32_SFLOAT -> R32_SFLOAT, R32_SFLOAT -> D32_SFLOAT ->
 *    R32_SFLOAT, S8_UINT -> R8_UINT, bit-exact.
 *   toff ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#define NI 256
#define NV 64
static uint32_t rng = 777;
static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng >> 8; }
static int wrap(int v, int n) { return ((v % n) + n) % n; }
static VkImage mkimg(struct vkt *t, VkFormat f, uint32_t w, uint32_t h, uint32_t mips, VkImageUsageFlags u, VkDeviceMemory *m)
{
   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = f,
      .extent = { w, h, 1 }, .mipLevels = mips, .arrayLayers = 1, .samples = 1, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = u };
   VkImage img; VKR(t->vkCreateImage(t->dev, &ici, NULL, &img));
   VkMemoryRequirements mr; t->vkGetImageMemoryRequirements(t->dev, img, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = vkt_memtype(t, mr.memoryTypeBits, 0) };
   VKR(t->vkAllocateMemory(t->dev, &mai, NULL, m)); VKR(t->vkBindImageMemory(t->dev, img, *m, 0));
   return img;
}
static void barrier(struct vkt *t, VkCommandBuffer cb, VkImage img, VkImageAspectFlags a, uint32_t mips, VkImageLayout from, VkImageLayout to)
{
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .oldLayout = from, .newLayout = to, .image = img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .subresourceRange = { a, 0, mips, 0, 1 } };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
}
static int check_texel(const uint32_t *got, int x, int y, int L, const char *what, int i)
{
   int n = 16 >> L;
   uint32_t ex = (uint32_t)wrap(x, n), ey = (uint32_t)wrap(y, n);
   int ok = got[0] == ex && got[1] == ey && got[2] == (uint32_t)L && got[3] == 7;
   VKT_CHECK(ok, "%s %d: got (%u %u %u %u) want (%u %u %d 7)", what, i, got[0], got[1], got[2], got[3], ex, ey, L);
   return 1;
}
/* copies between a depth or stencil aspect and a color image (bit-exact round trip) */
static int copies(struct vkt *t)
{
   int checks = 0;
   const uint32_t W = 32, H = 8;
   VkFormatProperties fp; t->vkGetPhysicalDeviceFormatProperties(t->pd, VK_FORMAT_S8_UINT, &fp);
   int has_s8 = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT) != 0;
   VkDeviceMemory m0, m1, m2, m3, m4;
   const VkImageUsageFlags tu = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
   VkImage d = mkimg(t, VK_FORMAT_D32_SFLOAT, W, H, 1, tu | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, &m0);
   VkImage c = mkimg(t, VK_FORMAT_R32_SFLOAT, W, H, 1, tu, &m1);
   VkImage c2 = mkimg(t, VK_FORMAT_R32_SFLOAT, W, H, 1, tu, &m2);
   VkImage s = has_s8 ? mkimg(t, VK_FORMAT_S8_UINT, W, H, 1, tu | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, &m3) : VK_NULL_HANDLE;
   VkImage c8 = has_s8 ? mkimg(t, VK_FORMAT_R8_UINT, W, H, 1, tu, &m4) : VK_NULL_HANDLE;
   struct vkt_buf up = vkt_buffer(t, W * H * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   struct vkt_buf up8 = vkt_buffer(t, W * H, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   struct vkt_buf rb = vkt_buffer(t, W * H * 4 * 3, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   float *df = up.map; uint8_t *sb = up8.map;
   for (uint32_t i = 0; i < W * H; i++) { df[i] = (float)(rnd() & 0xffff) / 65535.0f; sb[i] = (uint8_t)rnd(); }
   const VkImageLayout D = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, S = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   VkCommandBuffer cb = vkt_begin(t);
   barrier(t, cb, d, VK_IMAGE_ASPECT_DEPTH_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED, D);
   barrier(t, cb, c, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED, D);
   barrier(t, cb, c2, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED, D);
   VkBufferImageCopy r = { .imageSubresource = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1 }, .imageExtent = { W, H, 1 } };
   t->vkCmdCopyBufferToImage(cb, up.b, d, D, 1, &r);
   barrier(t, cb, d, VK_IMAGE_ASPECT_DEPTH_BIT, 1, D, S);
   VkImageCopy ic = { .srcSubresource = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1 }, .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                      .extent = { W, H, 1 } };
   t->vkCmdCopyImage(cb, d, S, c, D, 1, &ic);                         /* depth -> color */
   barrier(t, cb, c, VK_IMAGE_ASPECT_COLOR_BIT, 1, D, S);
   barrier(t, cb, d, VK_IMAGE_ASPECT_DEPTH_BIT, 1, S, D);
   /* clear-free round trip: color -> depth (overwrite) -> color2 */
   VkImageCopy ic2 = { .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .dstSubresource = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1 },
                       .extent = { W, H, 1 } };
   t->vkCmdCopyImage(cb, c, S, d, D, 1, &ic2);
   barrier(t, cb, d, VK_IMAGE_ASPECT_DEPTH_BIT, 1, D, S);
   t->vkCmdCopyImage(cb, d, S, c2, D, 1, &ic);
   barrier(t, cb, c2, VK_IMAGE_ASPECT_COLOR_BIT, 1, D, S);
   VkBufferImageCopy rc = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { W, H, 1 } };
   t->vkCmdCopyImageToBuffer(cb, c, S, rb.b, 1, &rc);
   rc.bufferOffset = W * H * 4;
   t->vkCmdCopyImageToBuffer(cb, c2, S, rb.b, 1, &rc);
   if (has_s8) {
      barrier(t, cb, s, VK_IMAGE_ASPECT_STENCIL_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED, D);
      barrier(t, cb, c8, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED, D);
      VkBufferImageCopy r8 = { .imageSubresource = { VK_IMAGE_ASPECT_STENCIL_BIT, 0, 0, 1 }, .imageExtent = { W, H, 1 } };
      t->vkCmdCopyBufferToImage(cb, up8.b, s, D, 1, &r8);
      barrier(t, cb, s, VK_IMAGE_ASPECT_STENCIL_BIT, 1, D, S);
      VkImageCopy ic8 = { .srcSubresource = { VK_IMAGE_ASPECT_STENCIL_BIT, 0, 0, 1 }, .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                          .extent = { W, H, 1 } };
      t->vkCmdCopyImage(cb, s, S, c8, D, 1, &ic8);
      barrier(t, cb, c8, VK_IMAGE_ASPECT_COLOR_BIT, 1, D, S);
      rc.bufferOffset = W * H * 8;
      t->vkCmdCopyImageToBuffer(cb, c8, S, rb.b, 1, &rc);
   }
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   vkt_submit(t, cb);
   if (t->gpu) {
      const uint32_t *a = up.map, *g = rb.map;
      int bad1 = 0, bad2 = 0, bad8 = 0;
      for (uint32_t i = 0; i < W * H; i++) { bad1 += g[i] != a[i]; bad2 += g[W * H + i] != a[i]; }
      if (has_s8) { const uint8_t *g8 = (const uint8_t *)rb.map + W * H * 8; for (uint32_t i = 0; i < W * H; i++) bad8 += g8[i] != sb[i]; }
      checks += 3;
      VKT_CHECK(!bad1, "D32F -> R32F copy: %d of %u texels differ", bad1, W * H);
      VKT_CHECK(!bad2, "R32F -> D32F -> R32F copy: %d of %u texels differ", bad2, W * H);
      VKT_CHECK(!bad8, "S8 -> R8_UINT copy: %d of %u texels differ%s", bad8, W * H, has_s8 ? "" : " (no S8_UINT)");
      if (!has_s8) printf("NOTE no S8_UINT transfer support\n");
   }
   return checks;
}
int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceMaintenance8FeaturesKHR m8 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_8_FEATURES_KHR, .maintenance8 = VK_TRUE };
   const char *ext[] = { "VK_KHR_maintenance8" };
   vkt_init(&t, argc, argv, &m8, ext, 1);
   int checks = 0;
   VkDeviceMemory im;
   VkImage img = mkimg(&t, VK_FORMAT_R8G8B8A8_UINT, 16, 16, 5, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &im);
   struct vkt_buf up = vkt_buffer(&t, 16 * 16 * 4 * 2, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   VkBufferImageCopy rg[5]; uint8_t *p = up.map; VkDeviceSize o = 0;
   for (uint32_t L = 0; L < 5; L++) {
      uint32_t n = 16 >> L;
      rg[L] = (VkBufferImageCopy){ .bufferOffset = o, .imageSubresource = { 1, L, 0, 1 }, .imageExtent = { n, n, 1 } };
      for (uint32_t y = 0; y < n; y++) for (uint32_t x = 0; x < n; x++) { p[o++] = x; p[o++] = y; p[o++] = L; p[o++] = 7; }
   }
   VkCommandBuffer cb = vkt_begin(&t);
   barrier(&t, cb, img, 1, 5, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
   t.vkCmdCopyBufferToImage(cb, up.b, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 5, rg);
   barrier(&t, cb, img, 1, 5, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
   vkt_submit(&t, cb);
   VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = VK_FORMAT_R8G8B8A8_UINT, .subresourceRange = { 1, 0, 5, 0, 1 } };
   VkImageView view; VKR(t.vkCreateImageView(t.dev, &vci, NULL, &view));
   VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST, .maxLod = 16 };
   VkSampler smp; VKR(t.vkCreateSampler(t.dev, &sci, NULL, &smp));
   struct vkt_buf in = vkt_buffer(&t, NI * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf out = vkt_buffer(&t, (2048 + NV * 2) * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   int32_t *iv = in.map;
   for (int i = 0; i < NI; i++) {
      int L = i % 4, n = 16 >> L;
      iv[i * 4 + 0] = (int)(rnd() % 16) - 8; iv[i * 4 + 1] = (int)(rnd() % 16) - 8;
      iv[i * 4 + 2] = (int)(rnd() % n); iv[i * 4 + 3] = (int)(rnd() % n);
   }
   VkDescriptorSetLayoutBinding bd[3] = {
      { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_ALL, NULL },
      { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL, NULL },
      { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 3, .pBindings = bd };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_ALL, .size = 16 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   VkDescriptorImageInfo ii = { smp, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
   VkDescriptorBufferInfo bi[2] = { { in.b, 0, VK_WHOLE_SIZE }, { out.b, 0, VK_WHOLE_SIZE } };
   VkWriteDescriptorSet w[2] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = 2, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = bi } };
   t.vkUpdateDescriptorSets(t.dev, 2, w, 0, NULL);
   const int32_t push[4] = { 5, -6, 16, 0 };
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(&t, "toff.comp"), .pName = "main" } };
   VkPipeline cp; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp));
   VkPipeline vp = vkt_graphics(&t, "toff.vert", "toff.frag", VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_FORMAT_R8G8B8A8_UINT, pl);
   VkPipeline fp = vkt_graphics(&t, "toffq.vert", "toff.frag", VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FORMAT_R8G8B8A8_UINT, pl);
   cb = vkt_begin(&t);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
   t.vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_ALL, 0, 16, push);
   t.vkCmdDispatch(cb, NI / 64, 1, 1);
   vkt_submit(&t, cb);
   struct vkt_target tg[3] = { vkt_target(&t, 4, 4, VK_FORMAT_R8G8B8A8_UINT, 4), vkt_target(&t, 16, 16, VK_FORMAT_R8G8B8A8_UINT, 4),
                               vkt_target(&t, 4, 4, VK_FORMAT_R8G8B8A8_UINT, 4) };
   VkClearColorValue cv = { .uint32 = { 0, 0, 0, 0 } };
   for (int k = 0; k < 3; k++) {
      cb = vkt_begin(&t);
      vkt_begin_render(&t, cb, &tg[k], &cv);
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, k == 0 ? vp : fp);
      t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &ds, 0, NULL);
      int32_t pf[4] = { 5, -6, (int32_t)tg[k].w, 0 };
      t.vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_ALL, 0, 16, pf);
      t.vkCmdDraw(cb, k == 0 ? NV : 3, 1, 0, 0);
      vkt_end_render(&t, cb, &tg[k]);
      vkt_submit(&t, cb);
   }
   if (t.gpu) {
      const uint32_t *ov = out.map;
      for (int i = 0; i < NI; i++) {
         int L = i % 4, ox = iv[i * 4], oy = iv[i * 4 + 1], tx = iv[i * 4 + 2], ty = iv[i * 4 + 3];
         const uint32_t *r = ov + (i * 5) * 4;
         checks += check_texel(r + 0, tx + ox, ty + oy, L, "CS lod divergent", i);
         checks += check_texel(r + 4, tx + push[0], ty + push[1], L, "CS lod uniform", i);
         checks += check_texel(r + 8, tx + ox, ty + oy, 0, "CS grad divergent", i);
         {  /* texelFetch outside the level is undefined: check in-range texels only */
            int n = 16 >> L, fx = (tx & (n - 1)) + ox, fy = (ty & (n - 1)) + oy;
            if (fx >= 0 && fx < n && fy >= 0 && fy < n)
               checks += check_texel(r + 12, fx, fy, L, "CS fetch divergent", i);
         }
         checks += check_texel(r + 16, tx + oy, ty + ox, L, "CS lod swapped", i);
      }
      for (int i = 0; i < NV; i++) {
         int L = i % 4, ox = iv[i * 4], oy = iv[i * 4 + 1], tx = iv[i * 4 + 2], ty = iv[i * 4 + 3];
         const uint32_t *r = ov + (2048 + i * 2) * 4;
         checks += check_texel(r + 0, tx + ox, ty + oy, L, "VS lod divergent", i);
         checks += check_texel(r + 4, tx + 5, ty - 6, L, "VS lod uniform", i);
      }
      for (int k = 1; k < 3; k++) {
         const uint8_t *px = tg[k].rb.map; int n = (int)tg[k].w, L = n == 16 ? 0 : 2;
         for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
            uint32_t g[4]; for (int c = 0; c < 4; c++) g[c] = px[(y * n + x) * 4 + c];
            int ox = (x * 3 + y) % 16 - 8, oy = (y * 5 + x) % 16 - 8;
            checks += check_texel(g, x + ox, y + oy, L, n == 16 ? "FS lod0" : "FS lod2", y * n + x);
         }
      }
   }
   checks += copies(&t);
   return vkt_done(&t, "toff", checks);
}

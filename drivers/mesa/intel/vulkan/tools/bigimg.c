/* Storage images past the binding table (Command HasVK on Haswell, far path): 4 bindings of
 * 300 storage-image descriptors (update-after-bind, partially bound) = 1200, more than the
 * 250-entry binding table, over 6 views (2 mips x 3 layers) of optimal-tiled 2D-array images.
 * Nonuniform imageLoad (rgba8), imageStore (r8, rgba16f), imageAtomicAdd (r32ui) and imageSize,
 * checked against buffer<->image copies done by the copy engine paths.
 *   bigimg ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#define NV 6
#define ND 300
static const uint32_t W[2] = { 37, 18 }, H[2] = { 19, 9 };
static uint32_t hash(uint32_t x)
{
   x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x;
}
static uint16_t half_of(float f) /* exact for the small values used here */
{
   union { float f; uint32_t u; } v = { f };
   uint32_t s = (v.u >> 16) & 0x8000, e = (v.u >> 23) & 0xff, m = v.u & 0x7fffff;
   if (!e) return s;
   return s | ((e - 127 + 15) << 10) | (m >> 13);
}
static const VkFormat fmts[4] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8_UNORM, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R32_UINT };
static const uint32_t bpp[4] = { 4, 1, 8, 4 };
static void lvl_layer(uint32_t v, uint32_t *l, uint32_t *a) { *l = v / 3; *a = v % 3; }
static VkDeviceSize view_off(int f, uint32_t v) /* tightly packed staging layout */
{
   VkDeviceSize o = 0;
   for (uint32_t u = 0; u < v; u++) o += W[u / 3] * H[u / 3] * bpp[f];
   return o;
}
static void barrier(struct vkt *t, VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to)
{
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
      .oldLayout = from, .newLayout = to, .image = img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .subresourceRange = { 1, 0, 2, 0, 3 } };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
}
static void copy_regions(VkBufferImageCopy *r, int f)
{
   for (uint32_t v = 0; v < NV; v++) {
      uint32_t l, a; lvl_layer(v, &l, &a);
      r[v] = (VkBufferImageCopy){ .bufferOffset = view_off(f, v), .imageSubresource = { 1, l, a, 1 },
                                  .imageExtent = { W[l], H[l], 1 } };
   }
}
int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   VkPhysicalDeviceVulkan12Properties p12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES };
   VkPhysicalDeviceProperties2 pp2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p12 };
   t.vkGetPhysicalDeviceProperties2(t.pd, &pp2);
   printf("UAB storage images per stage %u per set %u\n", p12.maxPerStageDescriptorUpdateAfterBindStorageImages,
          p12.maxDescriptorSetUpdateAfterBindStorageImages);
   checks++;
   VKT_CHECK(p12.maxPerStageDescriptorUpdateAfterBindStorageImages >= 500000 &&
             p12.maxDescriptorSetUpdateAfterBindStorageImages >= 500000, "UAB storage image limits");

   VkImage img[4]; VkDeviceMemory mem[4]; VkImageView view[4][NV];
   for (int f = 0; f < 4; f++) {
      VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmts[f],
         .extent = { W[0], H[0], 1 }, .mipLevels = 2, .arrayLayers = 3, .samples = 1, .tiling = VK_IMAGE_TILING_OPTIMAL,
         .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
      VKR(t.vkCreateImage(t.dev, &ici, NULL, &img[f]));
      VkMemoryRequirements mr; t.vkGetImageMemoryRequirements(t.dev, img[f], &mr);
      VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
                                   .memoryTypeIndex = vkt_memtype(&t, mr.memoryTypeBits, 0) };
      VKR(t.vkAllocateMemory(t.dev, &mai, NULL, &mem[f])); VKR(t.vkBindImageMemory(t.dev, img[f], mem[f], 0));
      for (uint32_t v = 0; v < NV; v++) {
         uint32_t l, a; lvl_layer(v, &l, &a);
         VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img[f],
            .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmts[f], .subresourceRange = { 1, l, 1, a, 1 } };
         VKR(t.vkCreateImageView(t.dev, &vci, NULL, &view[f][v]));
      }
   }
   const VkDeviceSize stage_size = view_off(2, NV);
   struct vkt_buf stg[4];
   for (int f = 0; f < 4; f++) { stg[f] = vkt_buffer(&t, stage_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT); memset(stg[f].map, 0, stage_size); }
   /* rgba8 contents */
   for (uint32_t v = 0; v < NV; v++) {
      uint32_t l = v / 3; uint8_t *p = (uint8_t *)stg[0].map + view_off(0, v);
      for (uint32_t y = 0; y < H[l]; y++) for (uint32_t x = 0; x < W[l]; x++, p += 4) {
         p[0] = x * 5 + v; p[1] = y * 11; p[2] = x ^ y; p[3] = 200 + v;
      }
   }
   memset(stg[1].map, 0x5a, stage_size); memset(stg[2].map, 0x5a, stage_size);
   VkBufferImageCopy reg[NV];
   VkCommandBuffer cb = vkt_begin(&t);
   for (int f = 0; f < 4; f++) {
      barrier(&t, cb, img[f], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
      copy_regions(reg, f);
      t.vkCmdCopyBufferToImage(cb, stg[f].b, img[f], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, NV, reg);
      barrier(&t, cb, img[f], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);
   }
   vkt_submit(&t, cb);

#define NO 4096u
   struct vkt_buf out = vkt_buffer(&t, NO * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   const VkDescriptorBindingFlags uab = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
   VkDescriptorBindingFlags bf[5] = { uab, uab, uab, uab, 0 };
   VkDescriptorSetLayoutBindingFlagsCreateInfo bfi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, .bindingCount = 5, .pBindingFlags = bf };
   VkDescriptorSetLayoutBinding bd[5];
   for (int f = 0; f < 4; f++) bd[f] = (VkDescriptorSetLayoutBinding){ f, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, ND, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
   bd[4] = (VkDescriptorSetLayoutBinding){ 4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &bfi,
      .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, .bindingCount = 5, .pBindings = bd };
   VkDescriptorSetLayoutSupport sup = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT };
   t.vkGetDescriptorSetLayoutSupport(t.dev, &lci, &sup);
   checks++; VKT_CHECK(sup.supported, "layout of 1200 storage images not supported");
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .size = 8 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 4 * ND }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
      .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(&t, "bigimg.comp"), .pName = "main" } };
   VkPipeline cp; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp));
   /* descriptors written after the pipeline exists (update-after-bind) */
   static VkDescriptorImageInfo ii[4][ND];
   VkWriteDescriptorSet w[5];
   for (int f = 0; f < 4; f++) {
      for (int k = 0; k < ND; k++) ii[f][k] = (VkDescriptorImageInfo){ VK_NULL_HANDLE, view[f][k % NV], VK_IMAGE_LAYOUT_GENERAL };
      w[f] = (VkWriteDescriptorSet){ .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = f, .descriptorCount = ND,
                                     .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = ii[f] };
   }
   VkDescriptorBufferInfo ob = { out.b, 0, VK_WHOLE_SIZE };
   w[4] = (VkWriteDescriptorSet){ .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 4, .descriptorCount = 1,
                                  .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &ob };
   t.vkUpdateDescriptorSets(t.dev, 5, w, 0, NULL);
   if (getenv("VKT_COMPILE_ONLY")) return vkt_done(&t, "bigimg", checks);

   uint32_t ntex = 0; for (uint32_t v = 0; v < NV; v++) ntex += W[v / 3] * H[v / 3];
   uint32_t pc[4][2] = { { 0, NO }, { 1, ntex }, { 2, NO }, { 3, NO } };
   uint32_t *o = out.map;
   static uint32_t got[4][NO * 4];
   for (int m = 0; m < 4; m++) {
      memset(out.map, 0xee, NO * 16);
      cb = vkt_begin(&t);
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
      t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
      t.vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 8, pc[m]);
      t.vkCmdDispatch(cb, (pc[m][1] + 63) / 64, 1, 1);
      VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                             .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_HOST_READ_BIT };
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
      if (m == 1 || m == 2) {
         for (int f = (m == 1 ? 1 : 3); f <= (m == 1 ? 2 : 3); f++) {
            copy_regions(reg, f);
            t.vkCmdCopyImageToBuffer(cb, img[f], VK_IMAGE_LAYOUT_GENERAL, stg[f].b, NV, reg);
         }
         VkMemoryBarrier hb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
         t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &hb, 0, NULL, 0, NULL);
      }
      vkt_submit(&t, cb);
      memcpy(got[m], o, NO * 16);
   }
   if (t.gpu) {
      int bad = 0;
      for (uint32_t j = 0; j < NO; j++) { /* loads */
         uint32_t h = hash(j), k = h % ND, v = k % NV, l = v / 3;
         uint32_t x = (h >> 9) % W[l], y = (h >> 17) % H[l];
         uint32_t e = ((x * 5 + v) & 255) | (((y * 11) & 255) << 8) | (((x ^ y) & 255) << 16) | ((200 + v) << 24);
         checks++;
         if (got[0][j * 4] != e && bad++ < 10)
            VKT_CHECK(0, "load j %u desc %u view %u (%u,%u): %08x want %08x", j, k, v, x, y, got[0][j * 4], e);
         else if (got[0][j * 4] != e) vkt_fail++;
      }
      bad = 0;
      for (uint32_t v = 0; v < NV; v++) { /* stores */
         uint32_t l = v / 3;
         const uint8_t *p8 = (uint8_t *)stg[1].map + view_off(1, v);
         const uint16_t *p16 = (uint16_t *)((uint8_t *)stg[2].map + view_off(2, v));
         for (uint32_t y = 0; y < H[l]; y++) for (uint32_t x = 0; x < W[l]; x++) {
            const uint32_t i = y * W[l] + x;
            uint8_t e8 = (x * 7 + y * 3 + v) & 255;
            uint16_t e16[4] = { half_of(x + 0.5f), half_of(y - 0.25f), half_of((float)v), half_of(-1.5f) };
            checks += 2;
            if (p8[i] != e8) { vkt_fail++; if (bad++ < 10) printf("FAIL r8 store view %u (%u,%u): %u want %u\n", v, x, y, p8[i], e8); }
            if (memcmp(&p16[i * 4], e16, 8)) { vkt_fail++; if (bad++ < 10) printf("FAIL rgba16f store view %u (%u,%u): %04x %04x %04x %04x want %04x %04x %04x %04x\n", v, x, y,
                  p16[i*4], p16[i*4+1], p16[i*4+2], p16[i*4+3], e16[0], e16[1], e16[2], e16[3]); }
         }
      }
      bad = 0;
      { /* atomics */
         static uint32_t sum[NV][19 * 37];
         for (uint32_t j = 0; j < NO; j++) {
            uint32_t h = hash(j * 3 + 1), k = h % ND, v = k % NV, l = v / 3;
            sum[v][((h >> 17) % H[l]) * W[l] + (h >> 9) % W[l]] += 1 + (j & 3);
         }
         for (uint32_t v = 0; v < NV; v++) {
            uint32_t l = v / 3; const uint32_t *p = (uint32_t *)((uint8_t *)stg[3].map + view_off(3, v));
            for (uint32_t i = 0; i < W[l] * H[l]; i++) {
               checks++;
               if (p[i] != sum[v][i]) { vkt_fail++; if (bad++ < 10) printf("FAIL atomic view %u texel %u: %u want %u\n", v, i, p[i], sum[v][i]); }
            }
         }
      }
      bad = 0;
      for (uint32_t j = 0; j < NO; j++) { /* sizes */
         uint32_t v = (j % ND) % NV, l = v / 3, e = W[l] | (H[l] << 16);
         for (int c = 0; c < 4; c++) {
            checks++;
            if (got[3][j * 4 + c] != e) { vkt_fail++; if (bad++ < 10) printf("FAIL size j %u binding %d: %08x want %08x\n", j, c, got[3][j * 4 + c], e); }
         }
      }
   }
   return vkt_done(&t, "bigimg", checks);
}

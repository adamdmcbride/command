/* samplerFilterMinmax: a 4x4 R32_SFLOAT texture with level 1 (2x2), read by
 * compute through samplers that reduce with MIN, MAX and WEIGHTED_AVERAGE
 * (linear filters, linear mipmaps, clamp to edge), bound and through a
 * 32-entry array indexed at run time (bindless). For each of 16 points and
 * LODs 0, 0.5 and 1 the result must be the min / max over the texels of
 * non-zero weight of the level(s) used (CPU reference below).
 *   minmax ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#include <math.h>
#define NP 16
#define NL 3

static const float lv0[16] = { 5, 9, 2, 7,  1, 8, 3, 6,  4, 0, 11, 13,  10, 15, 12, 14 };
static float lv1[4];

static float texel(int l, int x, int y)
{
   int s = l ? 2 : 4;
   x = x < 0 ? 0 : x >= s ? s - 1 : x;
   y = y < 0 ? 0 : y >= s ? s - 1 : y;
   return l ? lv1[y * 2 + x] : lv0[y * 4 + x];
}

static float ref_level(int l, float u, float v, int mode)
{
   int s = l ? 2 : 4;
   float a = u * s - 0.5f, b = v * s - 0.5f;
   int i = (int)floorf(a), j = (int)floorf(b);
   float fa = a - i, fb = b - j;
   float r = texel(l, i, j);
   for (int k = 1; k < 4; k++) {
      if (((k & 1) && fa == 0) || ((k & 2) && fb == 0))
         continue;
      float t = texel(l, i + (k & 1), j + (k >> 1));
      r = mode == 1 ? fminf(r, t) : fmaxf(r, t);
   }
   return r;
}

static float ref(float u, float v, float lod, int mode)
{
   if (lod <= 0)
      return ref_level(0, u, v, mode);
   float d = lod > 1 ? 1 : lod;
   int l0 = (int)floorf(d), l1 = l0 + 1 > 1 ? 1 : l0 + 1;
   float r0 = ref_level(l0, u, v, mode);
   if (d - l0 == 0)
      return r0;
   float r1 = ref_level(l1, u, v, mode);
   return mode == 1 ? fminf(r0, r1) : fmaxf(r0, r1);
}

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   for (int k = 0; k < 4; k++) lv1[k] = 20 + k * 3;

   VkPhysicalDeviceVulkan12Features f12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f12 };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &f2);
   VkPhysicalDeviceVulkan12Properties p12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES };
   VkPhysicalDeviceProperties2 pp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p12 };
   t.vkGetPhysicalDeviceProperties2(t.pd, &pp);
   checks += 2;
   VKT_CHECK(f12.samplerFilterMinmax, "samplerFilterMinmax false");
   VKT_CHECK(p12.filterMinmaxSingleComponentFormats, "filterMinmaxSingleComponentFormats false");
   VkFormatProperties fp;
   t.vkGetPhysicalDeviceFormatProperties(t.pd, VK_FORMAT_R32_SFLOAT, &fp);
   checks++;
   VKT_CHECK(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_MINMAX_BIT, "R32_SFLOAT no FILTER_MINMAX");
   t.vkGetPhysicalDeviceFormatProperties(t.pd, VK_FORMAT_D32_SFLOAT, &fp);
   checks++;
   VKT_CHECK(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_MINMAX_BIT, "D32_SFLOAT no FILTER_MINMAX");

   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
      .format = VK_FORMAT_R32_SFLOAT, .extent = { 4, 4, 1 }, .mipLevels = 2, .arrayLayers = 1,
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
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 2, 0, 1 } };
   VkImageView view; VKR(t.vkCreateImageView(t.dev, &vci, NULL, &view));

   struct vkt_buf up = vkt_buffer(&t, 80, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   memcpy(up.map, lv0, 64); memcpy((char *)up.map + 64, lv1, 16);
   VkCommandBuffer cb = vkt_begin(&t);
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = img, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 2, 0, 1 } };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   VkBufferImageCopy c[2] = {
      { .bufferOffset = 0, .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { 4, 4, 1 } },
      { .bufferOffset = 64, .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 1, 0, 1 }, .imageExtent = { 2, 2, 1 } } };
   t.vkCmdCopyBufferToImage(cb, up.b, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 2, c);
   ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
   ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; ib.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   vkt_submit(&t, cb);

   /* samplers: 0 weighted, 1 min, 2 max */
   VkSampler smp[3];
   for (int m = 0; m < 3; m++) {
      VkSamplerReductionModeCreateInfo rm = { .sType = VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO,
         .reductionMode = m == 0 ? VK_SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE :
                          m == 1 ? VK_SAMPLER_REDUCTION_MODE_MIN : VK_SAMPLER_REDUCTION_MODE_MAX };
      VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .pNext = &rm,
         .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
         .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
         .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 1 };
      VKR(t.vkCreateSampler(t.dev, &sci, NULL, &smp[m]));
   }

   /* set 0: binding 0..2 single combined samplers (bound), binding 3 a
    * 32-entry array (bindless), binding 4 the output */
   VkDescriptorSetLayoutBinding b[5] = {
      { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 5, .pBindings = b };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                 .module = vkt_shader(&t, "minmax.comp"), .pName = "main" } };
   VkPipeline p; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &p));
   checks++;
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 35 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   const uint32_t nout = 2 * 3 * NL * NP;
   struct vkt_buf out = vkt_buffer(&t, nout * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   VkDescriptorImageInfo ii[32];
   for (int k = 0; k < 32; k++)
      ii[k] = (VkDescriptorImageInfo){ smp[k % 3], view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
   VkDescriptorBufferInfo obi = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w[5];
   for (int k = 0; k < 3; k++)
      w[k] = (VkWriteDescriptorSet){ .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = k,
         .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii[k] };
   w[3] = (VkWriteDescriptorSet){ .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 3,
         .descriptorCount = 32, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = ii };
   w[4] = (VkWriteDescriptorSet){ .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 4,
         .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &obi };
   t.vkUpdateDescriptorSets(t.dev, 5, w, 0, NULL);

   cb = vkt_begin(&t);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
   t.vkCmdDispatch(cb, 1, 1, 1);
   vkt_submit(&t, cb);
   checks++;

   if (t.gpu) {
      const float *o = out.map;
      int bad = 0;
      for (int path = 0; path < 2; path++)
         for (int m = 1; m < 3; m++)
            for (int l = 0; l < NL; l++)
               for (int i = 0; i < NP; i++) {
                  /* the shader's points: */
                  float u = (i % 4) * 0.25f + 0.125f * (i / 4 % 2) + 0.0625f * (i / 8);
                  float v = (i / 4) * 0.25f + 0.1f;
                  float e = ref(u, v, l * 0.5f, m);
                  float g = o[((path * 3 + m) * NL + l) * NP + i];
                  checks++;
                  if (g != e && bad++ < 12)
                     VKT_CHECK(0, "%s %s lod %.1f (%.4f, %.4f) = %g expected %g", path ? "bindless" : "bound",
                               m == 1 ? "min" : "max", l * 0.5f, u, v, g, e);
               }
      if (bad > 12) VKT_CHECK(0, "%d wrong in all", bad);
   }
   return vkt_done(&t, "minmax", checks);
}

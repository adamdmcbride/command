/* VK_EXT_ycbcr_image_arrays check: a layered NV12 (G8_B8R8_2PLANE_420_UNORM) image,
 * each layer's two planes uploaded by vkCmdCopyBufferToImage (PLANE_0/PLANE_1 aspects,
 * all layers in one region), sampled in a compute shader through an immutable Y'CbCr
 * sampler (identity model, nearest, cosited) and compared with the uploaded bytes.
 * Also checks the feature bit and maxArrayLayers for the format.
 *   ycbcrarr ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include <math.h>
#include "vkt.h"

#define W 16
#define H 8
#define L 5
static uint8_t yv(int l, int x, int y) { return (uint8_t)(16 + 37 * l + 5 * x + 11 * y); }
static uint8_t cb(int l, int x, int y) { return (uint8_t)(200 - 29 * l + 3 * x + 7 * y); }
static uint8_t cr(int l, int x, int y) { return (uint8_t)(60 + 41 * l + 9 * x + 2 * y); }

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceYcbcrImageArraysFeaturesEXT yf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_YCBCR_IMAGE_ARRAYS_FEATURES_EXT };
   const char *exts[] = { VK_EXT_YCBCR_IMAGE_ARRAYS_EXTENSION_NAME };
   vkt_init(&t, argc, argv, &yf, exts, 1); /* queries and enables yf */
   int checks = 0;
   VKT_CHECK(yf.ycbcrImageArrays, "ycbcrImageArrays not reported"); checks++;
   const VkFormat fmt = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM;
   VkImageFormatProperties ifp;
   VKR(t.vkGetPhysicalDeviceImageFormatProperties(t.pd, fmt, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &ifp));
   VKT_CHECK(ifp.maxArrayLayers >= L, "maxArrayLayers %u", ifp.maxArrayLayers); checks++;
   printf("YCBCRARR maxArrayLayers=%u\n", ifp.maxArrayLayers);

   PFN_vkCreateSamplerYcbcrConversion csyc = (PFN_vkCreateSamplerYcbcrConversion)t.gipa(t.inst, "vkCreateSamplerYcbcrConversion");
   VkSamplerYcbcrConversionCreateInfo yci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_CREATE_INFO, .format = fmt,
      .ycbcrModel = VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_IDENTITY, .ycbcrRange = VK_SAMPLER_YCBCR_RANGE_ITU_FULL,
      .xChromaOffset = VK_CHROMA_LOCATION_COSITED_EVEN, .yChromaOffset = VK_CHROMA_LOCATION_COSITED_EVEN,
      .chromaFilter = VK_FILTER_NEAREST };
   VkSamplerYcbcrConversion conv; VKR(csyc(t.dev, &yci, NULL, &conv));
   VkSamplerYcbcrConversionInfo yinfo = { .sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO, .conversion = conv };

   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmt,
      .extent = { W, H, 1 }, .mipLevels = 1, .arrayLayers = L, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
   VkImage img; VKR(t.vkCreateImage(t.dev, &ici, NULL, &img));
   VkMemoryRequirements mr; t.vkGetImageMemoryRequirements(t.dev, img, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
                                .memoryTypeIndex = vkt_memtype(&t, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
   VkDeviceMemory mem; VKR(t.vkAllocateMemory(t.dev, &mai, NULL, &mem));
   VKR(t.vkBindImageMemory(t.dev, img, mem, 0));
   VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .pNext = &yinfo, .image = img,
      .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY, .format = fmt,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, L } };
   VkImageView view; VKR(t.vkCreateImageView(t.dev, &vci, NULL, &view));
   VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .pNext = &yinfo, .magFilter = VK_FILTER_NEAREST,
      .minFilter = VK_FILTER_NEAREST, .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE };
   VkSampler smp; VKR(t.vkCreateSampler(t.dev, &sci, NULL, &smp));

   /* staging: plane 0 (W*H per layer) for all layers, then plane 1 (W/2*H/2 CbCr pairs per layer) */
   const uint32_t p0 = W * H, p1 = (W / 2) * (H / 2) * 2;
   struct vkt_buf src = vkt_buffer(&t, (p0 + p1) * L, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   uint8_t *s = src.map;
   for (int l = 0; l < L; l++) {
      for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) s[l * p0 + y * W + x] = yv(l, x, y);
      for (int y = 0; y < H / 2; y++) for (int x = 0; x < W / 2; x++) {
         uint8_t *c = s + L * p0 + l * p1 + (y * (W / 2) + x) * 2;
         c[0] = cb(l, x, y); c[1] = cr(l, x, y);
      }
   }
   struct vkt_buf out = vkt_buffer(&t, W * H * L * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(out.map, 0xff, W * H * L * 16);

   VkDescriptorSetLayoutBinding b[2] = {
      { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, &smp },
      { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = b };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 12 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                 .module = vkt_shader(&t, "ycbcrarr.comp"), .pName = "main" } };
   VkPipeline p; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &p));
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   VkDescriptorImageInfo ii = { smp, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
   VkDescriptorBufferInfo bi = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w[2] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi } };
   t.vkUpdateDescriptorSets(t.dev, 2, w, 0, NULL);

   VkCommandBuffer cbuf = vkt_begin(&t);
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .image = img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, L } };
   t.vkCmdPipelineBarrier(cbuf, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   VkBufferImageCopy r[2] = {
      { .bufferOffset = 0, .imageSubresource = { VK_IMAGE_ASPECT_PLANE_0_BIT, 0, 0, L }, .imageExtent = { W, H, 1 } },
      { .bufferOffset = L * p0, .imageSubresource = { VK_IMAGE_ASPECT_PLANE_1_BIT, 0, 0, L }, .imageExtent = { W / 2, H / 2, 1 } } };
   t.vkCmdCopyBufferToImage(cbuf, src.b, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 2, r);
   ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
   ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; ib.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
   t.vkCmdPipelineBarrier(cbuf, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   t.vkCmdBindPipeline(cbuf, VK_PIPELINE_BIND_POINT_COMPUTE, p);
   t.vkCmdBindDescriptorSets(cbuf, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
   uint32_t push[3] = { W, H, L };
   t.vkCmdPushConstants(cbuf, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 12, push);
   t.vkCmdDispatch(cbuf, (W * H * L + 63) / 64, 1, 1);
   vkt_submit(&t, cbuf);

   if (t.gpu) {
      const float *o = out.map; int bad = 0;
      for (int l = 0; l < L; l++) for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
         const float *v = o + ((l * H + y) * W + x) * 4;
         float er = cr(l, x / 2, y / 2) / 255.0f, eg = yv(l, x, y) / 255.0f, eb = cb(l, x / 2, y / 2) / 255.0f;
         if (fabsf(v[0] - er) > 0.6f / 255 || fabsf(v[1] - eg) > 0.6f / 255 || fabsf(v[2] - eb) > 0.6f / 255) {
            if (bad++ < 6) printf("FAIL layer %d (%d,%d): got %.4f %.4f %.4f want %.4f %.4f %.4f\n", l, x, y, v[0], v[1], v[2], er, eg, eb);
         }
         checks++;
      }
      if (bad) { vkt_fail++; printf("YCBCRARR %d of %d texels wrong\n", bad, W * H * L); }
   }
   return vkt_done(&t, "ycbcrarr", checks);
}

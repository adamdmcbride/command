/* Bindless samplers on Haswell: 200 VkSamplers in one array (sampler table holds 128), each
 * picked by a push-constant index, in a compute shader (scalar FS/CS path) and a vertex
 * shader (vec4 path). Address modes REPEAT / MIRRORED_REPEAT / CLAMP_TO_EDGE /
 * CLAMP_TO_BORDER(white) give a different texel at u = 1.375 of a 4x1 texture.
 *   bsamp ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#ifndef N
#define N 200
#endif
#ifndef VS
#define VS "bsamp.vert"
#define CS "bsamp.comp"
#define NAME "bsamp"
#endif
static const uint8_t texels[4][4] = { { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 }, { 255, 255, 0, 255 } };
static const uint8_t white[4] = { 255, 255, 255, 255 };
static const uint8_t *expect(int k)
{
   switch (k % 4) {
   case 0: return texels[1];       /* REPEAT: 5.5 -> 1.5 */
   case 1: return texels[2];       /* MIRRORED_REPEAT: 2.5 */
   case 2: return texels[3];       /* CLAMP_TO_EDGE */
   default: return white;          /* CLAMP_TO_BORDER, opaque white */
   }
}
int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   /* texture */
   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
      .extent = { 4, 1, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = 1, .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
   VkImage img; VKR(t.vkCreateImage(t.dev, &ici, NULL, &img));
   VkMemoryRequirements mr; t.vkGetImageMemoryRequirements(t.dev, img, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = vkt_memtype(&t, mr.memoryTypeBits, 0) };
   VkDeviceMemory im; VKR(t.vkAllocateMemory(t.dev, &mai, NULL, &im)); VKR(t.vkBindImageMemory(t.dev, img, im, 0));
   struct vkt_buf up = vkt_buffer(&t, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   memcpy(up.map, texels, 16);
   VkCommandBuffer cb = vkt_begin(&t);
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .image = img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .subresourceRange = { 1, 0, 1, 0, 1 } };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   VkBufferImageCopy r = { .imageSubresource = { 1, 0, 0, 1 }, .imageExtent = { 4, 1, 1 } };
   t.vkCmdCopyBufferToImage(cb, up.b, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
   ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
   ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; ib.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   vkt_submit(&t, cb);
   VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = VK_FORMAT_R8G8B8A8_UNORM, .subresourceRange = { 1, 0, 1, 0, 1 } };
   VkImageView view; VKR(t.vkCreateImageView(t.dev, &vci, NULL, &view));
   /* samplers */
   static const VkSamplerAddressMode modes[4] = { VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT,
      VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER };
   VkSampler s[N]; VkDescriptorImageInfo si[N];
   for (int k = 0; k < N; k++) {
      VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .addressModeU = modes[k % 4],
         .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
         .borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE };
      VKR(t.vkCreateSampler(t.dev, &sci, NULL, &s[k]));
      si[k] = (VkDescriptorImageInfo){ s[k], VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED };
   }
   struct vkt_buf out = vkt_buffer(&t, N * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   VkDescriptorSetLayoutBinding bd[3] = {
      { 0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_ALL, NULL },
      { 1, VK_DESCRIPTOR_TYPE_SAMPLER, N, VK_SHADER_STAGE_ALL, NULL },
      { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 3, .pBindings = bd };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_ALL, .size = 16 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkDescriptorPoolSize ps[3] = { { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1 }, { VK_DESCRIPTOR_TYPE_SAMPLER, N }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 3, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   VkDescriptorImageInfo ii = { VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
   VkDescriptorBufferInfo bi = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w[3] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &ii },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = N, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER, .pImageInfo = si },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 2, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi } };
   t.vkUpdateDescriptorSets(t.dev, 3, w, 0, NULL);
   /* compute */
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(&t, CS), .pName = "main" } };
   VkPipeline cp; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp));
   cb = vkt_begin(&t);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
   for (uint32_t k = 0; k < N; k++) { t.vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_ALL, 0, 4, &k); t.vkCmdDispatch(cb, 1, 1, 1); }
   vkt_submit(&t, cb);
   /* graphics: one point per sampler, sampled in the vertex shader */
   struct vkt_target tg = vkt_target(&t, N, 1, VK_FORMAT_R8G8B8A8_UNORM, 4);
   VkPipeline gp = vkt_graphics(&t, VS, "bsamp.frag", VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_FORMAT_R8G8B8A8_UNORM, pl);
   cb = vkt_begin(&t);
   VkClearColorValue cv = { .float32 = { 0, 0, 0, 0 } };
   vkt_begin_render(&t, cb, &tg, &cv);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gp);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &ds, 0, NULL);
   for (uint32_t k = 0; k < N; k++) { t.vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_ALL, 0, 4, &k); t.vkCmdDraw(cb, 1, 1, 0, 0); }
   vkt_end_render(&t, cb, &tg);
   vkt_submit(&t, cb);
   if (t.gpu) {
      float *o = out.map; uint8_t *px = tg.rb.map;
      for (int k = 0; k < N; k++) {
         const uint8_t *e = expect(k);
         int okc = 1, okv = 1;
         for (int c = 0; c < 4; c++) {
            float d = o[k * 4 + c] - e[c] / 255.0f; if (d > 0.002f || d < -0.002f) okc = 0;
            if (px[k * 4 + c] != e[c]) okv = 0;
         }
         checks += 2;
         VKT_CHECK(okc, "CS sampler %d: %g %g %g %g want %u %u %u %u", k, o[k*4], o[k*4+1], o[k*4+2], o[k*4+3], e[0], e[1], e[2], e[3]);
         VKT_CHECK(okv, "VS sampler %d: %u %u %u %u want %u %u %u %u", k, px[k*4], px[k*4+1], px[k*4+2], px[k*4+3], e[0], e[1], e[2], e[3]);
      }
   }
   return vkt_done(&t, NAME, checks);
}

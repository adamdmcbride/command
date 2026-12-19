/* 524288 sampler descriptors in one variable-count, update-after-bind array (Vulkan's
 * descriptorIndexing minimum is 500000), 4 VkSamplers repeated (address mode k % 4), picked
 * with nonuniform indices over the whole array from compute (scalar) and vertex (vec4).
 *   bigsamp ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#define N (512u * 1024u)
#define NI 1024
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
   VkPhysicalDeviceVulkan12Properties p12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES };
   VkPhysicalDeviceProperties2 pp2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p12 };
   t.vkGetPhysicalDeviceProperties2(t.pd, &pp2);
   printf("UAB samplers per stage %u per set %u\n", p12.maxPerStageDescriptorUpdateAfterBindSamplers,
          p12.maxDescriptorSetUpdateAfterBindSamplers);
   static const VkSamplerAddressMode modes[4] = { VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT,
      VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER };
   VkSampler s4[4];
   for (int k = 0; k < 4; k++) {
      VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .addressModeU = modes[k],
         .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
         .borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE };
      VKR(t.vkCreateSampler(t.dev, &sci, NULL, &s4[k]));
   }
   VkDescriptorImageInfo *si = calloc(N, sizeof(*si));
   for (uint32_t k = 0; k < N; k++) si[k] = (VkDescriptorImageInfo){ s4[k % 4], VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED };
   struct vkt_buf out = vkt_buffer(&t, 2 * NI * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(out.map, 0, 2 * NI * 16);
   const VkDescriptorBindingFlags uab = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
                                        VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT;
   VkDescriptorBindingFlags bf[3] = { 0, 0, uab };
   VkDescriptorSetLayoutBindingFlagsCreateInfo bfi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, .bindingCount = 3, .pBindingFlags = bf };
   VkDescriptorSetLayoutBinding bd[3] = {
      { 0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_ALL, NULL },
      { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL, NULL },
      { 2, VK_DESCRIPTOR_TYPE_SAMPLER, N, VK_SHADER_STAGE_ALL, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &bfi,
      .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, .bindingCount = 3, .pBindings = bd };
   VkDescriptorSetVariableDescriptorCountLayoutSupport vs = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_LAYOUT_SUPPORT };
   VkDescriptorSetLayoutSupport sup = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT, .pNext = &vs };
   t.vkGetDescriptorSetLayoutSupport(t.dev, &lci, &sup);
   printf("layout support %u maxVariableDescriptorCount %u\n", sup.supported, vs.maxVariableDescriptorCount);
   checks += 2;
   VKT_CHECK(p12.maxPerStageDescriptorUpdateAfterBindSamplers >= N && p12.maxDescriptorSetUpdateAfterBindSamplers >= N,
             "UAB sampler limits %u %u", p12.maxPerStageDescriptorUpdateAfterBindSamplers, p12.maxDescriptorSetUpdateAfterBindSamplers);
   VKT_CHECK(sup.supported && vs.maxVariableDescriptorCount >= N, "layout support %u maxVariable %u", sup.supported, vs.maxVariableDescriptorCount);
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_ALL, .size = 8 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkDescriptorPoolSize ps[3] = { { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 }, { VK_DESCRIPTOR_TYPE_SAMPLER, N } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
      .maxSets = 1, .poolSizeCount = 3, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   uint32_t cnt = N;
   VkDescriptorSetVariableDescriptorCountAllocateInfo vai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO,
      .descriptorSetCount = 1, .pDescriptorCounts = &cnt };
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .pNext = &vai, .descriptorPool = dp,
      .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   VkDescriptorImageInfo ii = { VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
   VkDescriptorBufferInfo bi = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w[3] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &ii },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 2, .descriptorCount = N, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER, .pImageInfo = si } };
   t.vkUpdateDescriptorSets(t.dev, 3, w, 0, NULL);
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(&t, "bigsamp.comp"), .pName = "main" } };
   VkPipeline cp; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp));
   struct vkt_target tg = vkt_target(&t, 4, 1, VK_FORMAT_R8G8B8A8_UNORM, 4);
   VkPipeline gp = vkt_graphics(&t, "bigsamp.vert", "bsamp.frag", VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_FORMAT_R8G8B8A8_UNORM, pl);
   uint32_t pc[2] = { N, 0 };
   cb = vkt_begin(&t);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
   t.vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_ALL, 0, 8, pc);
   t.vkCmdDispatch(cb, NI / 64, 1, 1);
   VkClearColorValue cv = { .float32 = { 0, 0, 0, 0 } };
   vkt_begin_render(&t, cb, &tg, &cv);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gp);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &ds, 0, NULL);
   t.vkCmdDraw(cb, NI, 1, 0, 0);
   vkt_end_render(&t, cb, &tg);
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   vkt_submit(&t, cb);
   if (t.gpu) {
      const float *o = out.map;
      for (int st = 0; st < 2; st++)
         for (uint32_t j = 0; j < NI; j++) {
            const uint32_t k = j == 0 ? N - 1 : (j * 40961u + 7u) % N;
            const uint8_t *e = expect(k);
            int ok = 1;
            for (int c = 0; c < 4; c++) { float d = o[(st * NI + j) * 4 + c] - e[c] / 255.0f; if (d > 0.002f || d < -0.002f) ok = 0; }
            checks++;
            VKT_CHECK(ok, "%s pick %u (descriptor %u): %g %g %g %g", st ? "VS" : "CS", j, k,
                      o[(st * NI + j) * 4], o[(st * NI + j) * 4 + 1], o[(st * NI + j) * 4 + 2], o[(st * NI + j) * 4 + 3]);
         }
   }
   free(si);
   return vkt_done(&t, "bigsamp", checks);
}

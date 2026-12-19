/* Quake II RTX descriptor shape (NVIDIA/Q2RTX src/refresh/vkpt, 1.8.1).
 * Checks the device features Q2RTX enables (vkpt/main.c) and the limits its
 * global descriptor set needs (vkpt/textures.c: no binding flags, binding 0
 * COMBINED_IMAGE_SAMPLER x 8192 indexed non-uniformly, 68 single storage
 * images, 68 single combined samplers over the same images, ~8 more), then
 * runs one compute shader shaped like it (shaders/q2rtx.comp, 70 + 70):
 *   mode 0: set 0 with no binding flags, 8192 distinct textures, each
 *           invocation reads entry (i * 3001) % 8192; invocation 0 also reads
 *           the 70 single combined samplers and adds 1000 to the 70 storage
 *           images.
 *   mode 1: binding 0 UPDATE_AFTER_BIND | PARTIALLY_BOUND | VARIABLE_COUNT,
 *           variable count 2048, only even entries written, after the set
 *           was bound; invocations read even entries only.
 * Textures are layers of 1x1 R32_SFLOAT array images holding their own
 * number; textureLod returns it exactly.
 *   q2rtx ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#define NT 8192          /* NUM_GLOBAL_TEXTURES (vkpt/shader/constants.h) */
#define NS 70            /* storage images, and combined samplers over them */
#define NV 2048          /* variable count of mode 1 */

struct img { VkImage i; VkDeviceMemory m; };

static struct img make_image(struct vkt *t, VkFormat f, uint32_t layers, VkImageUsageFlags usage)
{
   struct img r;
   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = f,
      .extent = { 1, 1, 1 }, .mipLevels = 1, .arrayLayers = layers, .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
   VKR(t->vkCreateImage(t->dev, &ici, NULL, &r.i));
   VkMemoryRequirements mr; t->vkGetImageMemoryRequirements(t->dev, r.i, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
                                .memoryTypeIndex = vkt_memtype(t, mr.memoryTypeBits, 0) };
   VKR(t->vkAllocateMemory(t->dev, &mai, NULL, &r.m));
   VKR(t->vkBindImageMemory(t->dev, r.i, r.m, 0));
   return r;
}

static VkImageView make_view(struct vkt *t, VkImage i, VkFormat f, uint32_t layer)
{
   VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = i,
      .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = f,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, layer, 1 } };
   VkImageView v; VKR(t->vkCreateImageView(t->dev, &vci, NULL, &v));
   return v;
}

static void barrier(struct vkt *t, VkCommandBuffer cb, VkImage i, uint32_t layers, VkImageLayout from, VkImageLayout to)
{
   VkImageMemoryBarrier b = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
      .oldLayout = from, .newLayout = to, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = i, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers } };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &b);
}

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;

   /* --- features (vkt_init enabled every reported feature) */
   VkPhysicalDeviceVulkan12Features f12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f12 };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &f2);
   const VkPhysicalDeviceFeatures *f = &f2.features;
   struct { const char *n; VkBool32 v; } feat[] = {
#define F(x) { #x, f12.x }
      F(descriptorIndexing), F(runtimeDescriptorArray), F(shaderSampledImageArrayNonUniformIndexing),
      F(shaderStorageBufferArrayNonUniformIndexing), F(samplerFilterMinmax), F(bufferDeviceAddress), F(shaderFloat16),
      F(descriptorBindingPartiallyBound), F(descriptorBindingVariableDescriptorCount),
      F(descriptorBindingSampledImageUpdateAfterBind),
#undef F
#define F(x) { #x, f->x }
      F(robustBufferAccess), F(fullDrawIndexUint32), F(imageCubeArray), F(independentBlend), F(samplerAnisotropy),
      F(shaderStorageImageExtendedFormats), F(shaderUniformBufferArrayDynamicIndexing),
      F(shaderSampledImageArrayDynamicIndexing), F(shaderStorageBufferArrayDynamicIndexing),
      F(shaderStorageImageArrayDynamicIndexing), F(pipelineStatisticsQuery),
#undef F
   };
   for (unsigned k = 0; k < sizeof(feat) / sizeof(feat[0]); k++) {
      checks++;
      VKT_CHECK(feat[k].v, "feature %s false", feat[k].n);
      printf("FEATURE %s %d\n", feat[k].n, feat[k].v);
   }

   /* --- limits: everything counts against the non-update-after-bind limits */
   const VkPhysicalDeviceLimits *l = &t.props.limits;
   struct { const char *n; uint32_t v, min; } lim[] = {
#define L(x, m) { #x, l->x, m }
      L(maxPerStageDescriptorSamplers, NT + NS + 16), L(maxPerStageDescriptorSampledImages, NT + NS + 16),
      L(maxPerStageDescriptorStorageImages, NS + 8), L(maxPerStageDescriptorStorageBuffers, 32),
      L(maxPerStageDescriptorUniformBuffers, 12), L(maxPerStageResources, NT + 2 * NS + 64),
      L(maxDescriptorSetSamplers, NT + NS + 16), L(maxDescriptorSetSampledImages, NT + NS + 16),
      L(maxDescriptorSetStorageImages, NS + 8), L(maxDescriptorSetStorageBuffers, 32),
      L(maxBoundDescriptorSets, 4),
#undef L
   };
   for (unsigned k = 0; k < sizeof(lim) / sizeof(lim[0]); k++) {
      checks++;
      VKT_CHECK(lim[k].v >= lim[k].min, "%s %u < %u", lim[k].n, lim[k].v, lim[k].min);
      printf("LIMIT %s %u (need %u)\n", lim[k].n, lim[k].v, lim[k].min);
   }

   /* --- images */
   const uint32_t layers = l->maxImageArrayLayers < 2048 ? l->maxImageArrayLayers : 2048;
   const uint32_t nimg = (NT + layers - 1) / layers;
   struct img timg[16];
   VkImageView tview[NT];
   for (uint32_t k = 0; k < nimg; k++) {
      timg[k] = make_image(&t, VK_FORMAT_R32_SFLOAT, layers, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
      for (uint32_t j = 0; j < layers && k * layers + j < NT; j++)
         tview[k * layers + j] = make_view(&t, timg[k].i, VK_FORMAT_R32_SFLOAT, j);
   }
   struct img simg[NS];
   VkImageView sview[NS];
   for (uint32_t k = 0; k < NS; k++) {
      simg[k] = make_image(&t, VK_FORMAT_R32_UINT, 1, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                           VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
      sview[k] = make_view(&t, simg[k].i, VK_FORMAT_R32_UINT, 0);
   }
   struct vkt_buf up = vkt_buffer(&t, (NT + NS) * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   struct vkt_buf rb = vkt_buffer(&t, NS * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   float *uf = up.map; uint32_t *uu = (uint32_t *)up.map + NT;
   for (uint32_t k = 0; k < NT; k++) uf[k] = (float)k;
   for (uint32_t k = 0; k < NS; k++) uu[k] = 0x5000 + k;
   VkCommandBuffer cb = vkt_begin(&t);
   for (uint32_t k = 0; k < nimg; k++) {
      uint32_t n = NT - k * layers < layers ? NT - k * layers : layers;
      barrier(&t, cb, timg[k].i, layers, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
      VkBufferImageCopy c = { .bufferOffset = (VkDeviceSize)k * layers * 4,
         .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, n }, .imageExtent = { 1, 1, 1 } };
      t.vkCmdCopyBufferToImage(cb, up.b, timg[k].i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
      barrier(&t, cb, timg[k].i, layers, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
   }
   for (uint32_t k = 0; k < NS; k++) {
      barrier(&t, cb, simg[k].i, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
      VkBufferImageCopy c = { .bufferOffset = (VkDeviceSize)(NT + k) * 4,
         .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { 1, 1, 1 } };
      t.vkCmdCopyBufferToImage(cb, up.b, simg[k].i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
      barrier(&t, cb, simg[k].i, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);
   }
   vkt_submit(&t, cb);
   checks++;

   VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_NEAREST,
      .minFilter = VK_FILTER_NEAREST, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
      .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 0 };
   VkSampler smp; VKR(t.vkCreateSampler(t.dev, &sci, NULL, &smp));

   /* --- layouts: set 0 shaped like the global set, set 1 the output buffer */
   static VkDescriptorSetLayoutBinding b[1 + 2 * NS];
   b[0] = (VkDescriptorSetLayoutBinding){ 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, NT, VK_SHADER_STAGE_ALL, NULL };
   for (uint32_t k = 0; k < NS; k++) {
      b[1 + k] = (VkDescriptorSetLayoutBinding){ 1 + k, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_ALL, NULL };
      b[1 + NS + k] = (VkDescriptorSetLayoutBinding){ 1 + NS + k, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_ALL, NULL };
   }
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                           .bindingCount = 1 + 2 * NS, .pBindings = b };
   VkDescriptorSetLayoutSupport sup = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT };
   t.vkGetDescriptorSetLayoutSupport(t.dev, &lci, &sup);
   checks++;
   VKT_CHECK(sup.supported, "global set layout (no flags) not supported");
   VkDescriptorSetLayout dsl[2];
   VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl[0]));

   static VkDescriptorBindingFlags bf[1 + 2 * NS];
   bf[0] = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
           VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT;
   VkDescriptorSetLayoutBindingFlagsCreateInfo bfci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
                                                       .bindingCount = 1 + 2 * NS, .pBindingFlags = bf };
   VkDescriptorSetLayoutCreateInfo lci1 = lci;
   lci1.pNext = &bfci;
   lci1.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
   VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci1, NULL, &dsl[1]));

   VkDescriptorSetLayoutBinding ob = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL, NULL };
   VkDescriptorSetLayoutCreateInfo olci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &ob };
   VkDescriptorSetLayout odsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &olci, NULL, &odsl));

   VkPushConstantRange pcr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 8 };
   VkPipelineLayout pl[2]; VkPipeline p[2];
   VkShaderModule sm = vkt_shader(&t, "q2rtx.comp");
   for (int m = 0; m < 2; m++) {
      VkDescriptorSetLayout sets[2] = { dsl[m], odsl };
      VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 2,
                                          .pSetLayouts = sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
      VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl[m]));
      VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl[m],
         .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                    .module = sm, .pName = "main" } };
      VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &p[m]));
      checks++;
   }

   /* --- sets */
   VkDescriptorPoolSize ps[3] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, NT + NS },
                                  { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, NS }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 3,
                                       .poolSizeCount = 3, .pPoolSizes = ps };
   VkDescriptorPool dp[2];
   VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp[0]));
   dpci.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
   VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp[1]));
   VkDescriptorSet gs[2], os[2];
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp[0],
                                        .descriptorSetCount = 1, .pSetLayouts = &dsl[0] };
   VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &gs[0]));
   uint32_t vc = NV;
   VkDescriptorSetVariableDescriptorCountAllocateInfo vci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO, .descriptorSetCount = 1, .pDescriptorCounts = &vc };
   dsai.pNext = &vci; dsai.descriptorPool = dp[1]; dsai.pSetLayouts = &dsl[1];
   VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &gs[1]));
   dsai.pNext = NULL; dsai.descriptorPool = dp[0]; dsai.pSetLayouts = &odsl;
   struct vkt_buf out[2];
   for (int m = 0; m < 2; m++) {
      VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &os[m]));
      out[m] = vkt_buffer(&t, (NT + NS) * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
      memset(out[m].map, 0xff, (NT + NS) * 4);
      VkDescriptorBufferInfo obi = { out[m].b, 0, VK_WHOLE_SIZE };
      VkWriteDescriptorSet w = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = os[m], .dstBinding = 0,
                                 .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &obi };
      t.vkUpdateDescriptorSets(t.dev, 1, &w, 0, NULL);
   }
   /* single bindings of both sets, and the full array of set 0 */
   static VkDescriptorImageInfo ii[NT];
   for (int m = 0; m < 2; m++) {
      for (uint32_t k = 0; k < NS; k++) {
         VkDescriptorImageInfo si = { VK_NULL_HANDLE, sview[k], VK_IMAGE_LAYOUT_GENERAL };
         VkDescriptorImageInfo ci = { smp, sview[k], VK_IMAGE_LAYOUT_GENERAL };
         VkWriteDescriptorSet w[2] = {
            { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = gs[m], .dstBinding = 1 + k, .descriptorCount = 1,
              .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &si },
            { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = gs[m], .dstBinding = 1 + NS + k, .descriptorCount = 1,
              .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ci } };
         t.vkUpdateDescriptorSets(t.dev, 2, w, 0, NULL);
      }
   }
   for (uint32_t k = 0; k < NT; k++)
      ii[k] = (VkDescriptorImageInfo){ smp, tview[k], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
   VkWriteDescriptorSet wa = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = gs[0], .dstBinding = 0,
                               .descriptorCount = NT, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = ii };
   t.vkUpdateDescriptorSets(t.dev, 1, &wa, 0, NULL);

   /* --- record both dispatches, then write mode 1's even entries (update after bind) */
   cb = vkt_begin(&t);
   for (int m = 0; m < 2; m++) {
      uint32_t pc[2] = { m ? NV : NT, (uint32_t)m };
      VkDescriptorSet sets[2] = { gs[m], os[m] };
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p[m]);
      t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl[m], 0, 2, sets, 0, NULL);
      t.vkCmdPushConstants(cb, pl[m], VK_SHADER_STAGE_COMPUTE_BIT, 0, 8, pc);
      t.vkCmdDispatch(cb, pc[0] / 64, 1, 1);
   }
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   for (uint32_t k = 0; k < NS; k++) {
      VkBufferImageCopy c = { .bufferOffset = k * 4, .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                              .imageExtent = { 1, 1, 1 } };
      t.vkCmdCopyImageToBuffer(cb, simg[k].i, VK_IMAGE_LAYOUT_GENERAL, rb.b, 1, &c);
   }
   for (uint32_t j = 0; j < NV; j += 2) {
      VkDescriptorImageInfo e = { smp, tview[(j * 5 + 7) % NT], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
      VkWriteDescriptorSet w = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = gs[1], .dstBinding = 0,
                                 .dstArrayElement = j, .descriptorCount = 1,
                                 .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &e };
      t.vkUpdateDescriptorSets(t.dev, 1, &w, 0, NULL);
   }
   vkt_submit(&t, cb);
   checks++;

   if (t.gpu) {
      uint32_t *o0 = out[0].map, *o1 = out[1].map, *r = rb.map;
      int bad = 0;
      for (uint32_t i = 0; i < NT; i++) {
         uint32_t e = (i * 3001u) % NT;
         if (o0[i] != e && bad++ < 8) VKT_CHECK(0, "mode 0 invocation %u read %u expected %u", i, o0[i], e);
      }
      checks++;
      VKT_CHECK(!bad, "mode 0: %d of %d non-uniform reads wrong", bad, NT);
      bad = 0;
      for (uint32_t i = 0; i < NV; i++) {
         uint32_t j = ((i * 3001u) % NV) & ~1u, e = (j * 5 + 7) % NT;
         if (o1[i] != e && bad++ < 8) VKT_CHECK(0, "mode 1 invocation %u read %u expected %u", i, o1[i], e);
      }
      checks++;
      VKT_CHECK(!bad, "mode 1: %d of %d reads wrong", bad, NV);
      bad = 0;
      for (uint32_t k = 0; k < NS; k++) {
         if (o0[NT + k] != 0x5000 + k && bad++ < 8)
            VKT_CHECK(0, "combined sampler %u read %x expected %x", k, o0[NT + k], 0x5000 + k);
         if (r[k] != 0x5000 + k + 1000 && bad++ < 8)
            VKT_CHECK(0, "storage image %u holds %x expected %x", k, r[k], 0x5000 + k + 1000);
      }
      checks++;
      VKT_CHECK(!bad, "%d of %d single bindings wrong", bad, 2 * NS);
   }
   return vkt_done(&t, "q2rtx", checks);
}

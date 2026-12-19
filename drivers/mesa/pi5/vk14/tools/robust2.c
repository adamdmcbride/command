/* VK_EXT_robustness2 robustBufferAccess2 check: buffer loads/stores/atomics
 * per component, and vertex attributes out of bounds of their buffer range.
 *   robust2 ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#define W 8
#define H 8
#define G 0xdeadbeefu

static VkDescriptorSetLayoutBinding bnd(uint32_t i, VkDescriptorType ty)
{
   return (VkDescriptorSetLayoutBinding){ .binding = i, .descriptorType = ty, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_ALL };
}

int main(int argc, char **argv)
{
   struct vkt t;
   const char *exts[] = { "VK_EXT_robustness2" };
   VkPhysicalDeviceRobustness2FeaturesEXT r2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT,
      .robustBufferAccess2 = VK_TRUE, .robustImageAccess2 = VK_TRUE, .nullDescriptor = VK_TRUE };
   vkt_init(&t, argc, argv, &r2, exts, 1);
   int checks = 0;

   /* ---- compute: buffers ---- */
   struct vkt_buf src = vkt_buffer(&t, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
   struct vkt_buf out = vkt_buffer(&t, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf dst = vkt_buffer(&t, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   for (uint32_t i = 0; i < 64; i++) { ((uint32_t *)src.map)[i] = i + 1; ((uint32_t *)dst.map)[i] = G; }
   VkDescriptorSetLayoutBinding b[5] = { bnd(0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER), bnd(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),
      bnd(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER), bnd(3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER), bnd(4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 5, .pBindings = b };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_ALL, .size = 16 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout cl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &cl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = cl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(&t, "robust2.comp"), .pName = "main" } };
   VkPipeline cp; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp));
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 8 }, { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet set; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &set));
   VkDescriptorBufferInfo bi[5] = { { src.b, 0, 20 }, { out.b, 0, VK_WHOLE_SIZE }, { dst.b, 0, 20 }, { src.b, 0, 20 }, { src.b, 0, 22 } };
   for (uint32_t i = 0; i < 5; i++) {
      VkWriteDescriptorSet w = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = i, .descriptorCount = 1,
         .descriptorType = b[i].descriptorType, .pBufferInfo = &bi[i] };
      t.vkUpdateDescriptorSets(t.dev, 1, &w, 0, NULL);
   }

   /* ---- graphics: vertex input ---- */
   VkFormat fmt = VK_FORMAT_R32G32B32A32_UINT;
   struct vkt_target tg = vkt_target(&t, W, H, fmt, 16);
   struct vkt_buf vb = vkt_buffer(&t, 512, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
   uint32_t *vw = vb.map;
   for (uint32_t i = 0; i < 128; i++) vw[i] = G;
   for (uint32_t v = 0; v < 3; v++) { vw[v * 4] = 10 + v; vw[v * 4 + 1] = 20 + v; vw[v * 4 + 2] = 30 + v; }
   for (uint32_t e = 0; e < 2; e++) for (uint32_t c = 0; c < 4; c++) vw[64 + e * 4 + c] = 100 * (c + 1) + e;
   VkPipelineLayoutCreateInfo gplci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout gl; VKR(t.vkCreatePipelineLayout(t.dev, &gplci, NULL, &gl));
   VkPipelineShaderStageCreateInfo st[2] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vkt_shader(&t, "robust2.vert"), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = vkt_shader(&t, "passu4.frag"), .pName = "main" } };
   VkVertexInputBindingDescription vbd[2] = { { 0, 16, VK_VERTEX_INPUT_RATE_VERTEX }, { 1, 16, VK_VERTEX_INPUT_RATE_INSTANCE } };
   VkVertexInputAttributeDescription vad[2] = { { 0, 0, VK_FORMAT_R32G32B32_UINT, 0 }, { 1, 1, VK_FORMAT_R32G32B32A32_UINT, 0 } };
   VkVertexInputBindingDivisorDescription div = { 1, 2 };
   VkPipelineVertexInputDivisorStateCreateInfo vds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO,
      .vertexBindingDivisorCount = 1, .pVertexBindingDivisors = &div };
   VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, .pNext = &vds,
      .vertexBindingDescriptionCount = 2, .pVertexBindingDescriptions = vbd, .vertexAttributeDescriptionCount = 2, .pVertexAttributeDescriptions = vad };
   VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST };
   VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
   VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1 };
   VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1 };
   VkPipelineColorBlendAttachmentState cba = { .colorWriteMask = 0xf };
   VkPipelineColorBlendStateCreateInfo cbs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba };
   VkDynamicState ds[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
   VkPipelineDynamicStateCreateInfo dyn = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = ds };
   VkPipelineRenderingCreateInfo rci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt };
   VkGraphicsPipelineCreateInfo gci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &rci, .stageCount = 2, .pStages = st,
      .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vps, .pRasterizationState = &rs, .pMultisampleState = &ms,
      .pColorBlendState = &cbs, .pDynamicState = &dyn, .layout = gl };
   VkPipeline gp; VKR(t.vkCreateGraphicsPipelines(t.dev, VK_NULL_HANDLE, 1, &gci, NULL, &gp));

   VkCommandBuffer cb = vkt_begin(&t);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cl, 0, 1, &set, 0, NULL);
   uint32_t pc[4] = { 1, 2, 3, 0 };
   t.vkCmdPushConstants(cb, cl, VK_SHADER_STAGE_ALL, 0, 16, pc);
   t.vkCmdDispatch(cb, 1, 1, 1);
   VkClearColorValue clear = { .uint32 = { G, G, G, G } };
   uint32_t frames[2][W * H * 4];
   for (uint32_t which = 0; which < 2; which++) {
      if (which) { vkt_submit(&t, cb); if (t.gpu) memcpy(frames[0], tg.rb.map, sizeof(frames[0])); cb = vkt_begin(&t); }
      vkt_begin_render(&t, cb, &tg, &clear);
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gp);
      VkBuffer bufs[2] = { vb.b, vb.b };
      VkDeviceSize offs[2] = { 0, 256 }, sizes[2] = { 48, 32 }, strides[2] = { 16, 16 };
      t.vkCmdBindVertexBuffers2(cb, 0, 2, bufs, offs, sizes, strides);
      t.vkCmdPushConstants(cb, gl, VK_SHADER_STAGE_ALL, 0, 4, &which);
      t.vkCmdDraw(cb, 6, 6, 0, 0);
      vkt_end_render(&t, cb, &tg);
   }
   vkt_submit(&t, cb);
   checks++;
   if (t.gpu) {
      memcpy(frames[1], tg.rb.map, sizeof(frames[1]));
      const uint32_t *r = out.map, *d = dst.map;
      uint32_t ex[8][4] = { { 1, 2, 3, 4 }, { 5, 0, 0, 0 }, { 0, 0, 0, 0 }, { 1, 2, 3, 4 }, { 5, 0, 0, 0 }, { 0, 0, 0, 0 },
                            { 5, 0, 0, 0 }, { 0, G, 0, 0 } };
      for (int i = 0; i < 8; i++) {
         checks++;
         VKT_CHECK(!memcmp(&r[i * 4], ex[i], 16), "load %d = %x %x %x %x expected %x %x %x %x", i,
                   r[i * 4], r[i * 4 + 1], r[i * 4 + 2], r[i * 4 + 3], ex[i][0], ex[i][1], ex[i][2], ex[i][3]);
      }
      for (int i = 0; i < 64; i++) {
         uint32_t e = i == 4 ? 100 : i == 1 ? G + 1 : G;
         checks++;
         VKT_CHECK(d[i] == e, "dst word %d = %x expected %x", i, d[i], e);
      }
      for (uint32_t which = 0; which < 2; which++)
         for (uint32_t y = 0; y < H; y++)
            for (uint32_t x = 0; x < W; x++) {
               uint32_t e[4] = { G, G, G, G };
               if (x < 6 && y < 6) {
                  if (which == 0) {
                     if (x < 3) { e[0] = 10 + x; e[1] = 20 + x; e[2] = 30 + x; e[3] = 1; }
                     else { e[0] = e[1] = e[2] = 0; e[3] = 1; }
                  } else {
                     for (int c = 0; c < 4; c++) e[c] = y < 4 ? 100 * (c + 1) + y / 2 : 0;
                  }
               }
               const uint32_t *p = &frames[which][(y * W + x) * 4];
               checks++;
               VKT_CHECK(!memcmp(p, e, 16), "attr %u pixel %u,%u = %x %x %x %x expected %x %x %x %x", which, x, y,
                         p[0], p[1], p[2], p[3], e[0], e[1], e[2], e[3]);
            }
   }
   return vkt_done(&t, "robust2", checks);
}

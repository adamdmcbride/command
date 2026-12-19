/* shaderCullDistance check: four quads, two culled by cull distances
 * (one through the second vec4 of distances), one with only some negative
 * vertices (drawn); the same through a pass-through geometry shader.
 *   cull ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#define W 32
#define H 32
#define G 0xdeadbeefu

static VkPipeline pipe(struct vkt *t, VkPipelineLayout l, int gs)
{
   VkFormat fmt = VK_FORMAT_R32G32B32A32_UINT;
   VkPipelineShaderStageCreateInfo st[3] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
        .module = vkt_shader(t, "cull.vert"), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
        .module = vkt_shader(t, "passu4.frag"), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_GEOMETRY_BIT,
        .module = gs ? vkt_shader(t, "cull.geom") : VK_NULL_HANDLE, .pName = "main" } };
   VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
   VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
   VkViewport vp = { 0, 0, W, H, 0, 1 };
   VkRect2D sc = { { 0, 0 }, { W, H } };
   VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1, .pViewports = &vp, .scissorCount = 1, .pScissors = &sc };
   VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1 };
   VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1 };
   VkPipelineColorBlendAttachmentState cba = { .colorWriteMask = 0xf };
   VkPipelineColorBlendStateCreateInfo cbs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1, .pAttachments = &cba };
   VkPipelineRenderingCreateInfo rci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
      .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt };
   VkGraphicsPipelineCreateInfo gci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &rci,
      .stageCount = gs ? 3 : 2, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia,
      .pViewportState = &vps, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cbs,
      .layout = l };
   VkPipeline p; VKR(t->vkCreateGraphicsPipelines(t->dev, VK_NULL_HANDLE, 1, &gci, NULL, &p));
   return p;
}

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &f2);
   checks++;
   VKT_CHECK(f2.features.shaderCullDistance, "shaderCullDistance %d", f2.features.shaderCullDistance);
   checks++;
   VKT_CHECK(t.props.limits.maxCullDistances >= 8 && t.props.limits.maxCombinedClipAndCullDistances >= 8,
             "maxCullDistances %u combined %u", t.props.limits.maxCullDistances,
             t.props.limits.maxCombinedClipAndCullDistances);

   VkPipelineLayout l = vkt_empty_layout(&t);
   for (int gs = 0; gs < 2; gs++) {
      VkPipeline p = pipe(&t, l, gs);
      struct vkt_target tg = vkt_target(&t, W, H, VK_FORMAT_R32G32B32A32_UINT, 16);
      VkClearColorValue clear = { .uint32 = { G, G, G, G } };
      VkCommandBuffer cb = vkt_begin(&t);
      vkt_begin_render(&t, cb, &tg, &clear);
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
      t.vkCmdDraw(cb, 6, 4, 0, 0);
      vkt_end_render(&t, cb, &tg);
      vkt_submit(&t, cb);
      checks++;
      if (t.gpu) {
         const uint32_t *px = tg.rb.map;
         for (uint32_t y = 0; y < H; y++)
            for (uint32_t x = 0; x < W; x++) {
               uint32_t i = (y >= 16) * 2 + (x >= 16);
               uint32_t e[4] = { i + 1, 0, 0, 1 };
               if (i == 1 || i == 3)
                  e[0] = e[1] = e[2] = e[3] = G;
               const uint32_t *q = &px[(y * W + x) * 4];
               checks++;
               VKT_CHECK(!memcmp(q, e, 16), "gs %d pixel %u,%u = %x %x %x %x expected %x", gs, x, y,
                         q[0], q[1], q[2], q[3], e[0]);
            }
      }
   }
   return vkt_done(&t, "cull", checks);
}

/* multiViewport check: a geometry shader selects 4 viewports (one with a
 * negative height), each with its own depth range and scissor; then a
 * single-viewport pipeline draws in the same command buffer. Then the same
 * four viewports are selected by the vertex shader alone
 * (VK_EXT_shader_viewport_index_layer, shaders/mvl.vert).
 *   mviewport ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#define W 32
#define H 32
#define G 0xdeadbeefu

/* gs: 0 plain points, 1 geometry shader viewports, 2 vertex shader viewports */
static VkPipeline pipe(struct vkt *t, VkPipelineLayout l, int gs, uint32_t nvp)
{
   const char *vs = gs == 2 ? "mvl.vert" : gs ? "mvp.vert" : "plain.vert";
   VkFormat fmt = VK_FORMAT_R32G32B32A32_UINT;
   VkPipelineShaderStageCreateInfo st[3] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
        .module = vkt_shader(t, vs), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
        .module = vkt_shader(t, gs ? "mvp.frag" : "passu4.frag"), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_GEOMETRY_BIT,
        .module = gs == 1 ? vkt_shader(t, "mvp.geom") : VK_NULL_HANDLE, .pName = "main" } };
   VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
   VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = gs == 2 ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST : VK_PRIMITIVE_TOPOLOGY_POINT_LIST };
   VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = nvp, .scissorCount = nvp };
   VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1 };
   VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1 };
   VkPipelineColorBlendAttachmentState cba = { .colorWriteMask = 0xf };
   VkPipelineColorBlendStateCreateInfo cbs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1, .pAttachments = &cba };
   VkDynamicState ds[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
   VkPipelineDynamicStateCreateInfo dyn = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
      .dynamicStateCount = 2, .pDynamicStates = ds };
   VkPipelineRenderingCreateInfo rci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
      .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt };
   VkGraphicsPipelineCreateInfo gci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &rci,
      .stageCount = gs == 1 ? 3 : 2, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia,
      .pViewportState = &vps, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cbs,
      .pDynamicState = &dyn, .layout = l };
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
   VkPhysicalDeviceFeatures f = f2.features;
   checks++;
   VKT_CHECK(f.multiViewport && f.geometryShader, "multiViewport %d geometryShader %d", f.multiViewport, f.geometryShader);
   checks++;
   VKT_CHECK(t.props.limits.maxViewports >= 16, "maxViewports %u", t.props.limits.maxViewports);
   VkPhysicalDeviceVulkan12Features f12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
   VkPhysicalDeviceFeatures2 f2b = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f12 };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &f2b);
   checks++;
   VKT_CHECK(f12.shaderOutputViewportIndex && f12.shaderOutputLayer,
             "shaderOutputViewportIndex %d shaderOutputLayer %d",
             f12.shaderOutputViewportIndex, f12.shaderOutputLayer);

   VkPipelineLayout l = vkt_empty_layout(&t);
   VkPipeline mp = pipe(&t, l, 1, 4), sp = pipe(&t, l, 0, 1);
   struct vkt_target tg = vkt_target(&t, W, H, VK_FORMAT_R32G32B32A32_UINT, 16);
   VkClearColorValue clear = { .uint32 = { G, G, G, G } };

   VkCommandBuffer cb = vkt_begin(&t);
   vkt_begin_render(&t, cb, &tg, &clear);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, mp);
   VkViewport v01[2] = { { 0, 0, 16, 16, 0.0f, 0.5f }, { 16, 0, 16, 16, 0.1f, 0.6f } };
   VkViewport v23[2] = { { 0, 16, 16, 16, 0.2f, 0.7f }, { 16, 32, 16, -16, 0.3f, 0.8f } };
   t.vkCmdSetViewport(cb, 0, 2, v01);
   t.vkCmdSetViewport(cb, 2, 2, v23);
   VkRect2D full = { { 0, 0 }, { W, H } };
   VkRect2D sc[3] = { full, full, { { 16, 16 }, { 8, 16 } } };
   t.vkCmdSetScissor(cb, 0, 1, &full);
   t.vkCmdSetScissor(cb, 1, 3, sc);
   t.vkCmdDraw(cb, 1, 1, 0, 0);
   /* single viewport again: points in row 0 at x = 0..31 (plain.vert) over
    * the whole target; the hardware viewport must be restored */
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, sp);
   VkViewport vfull = { 0, 0, W, H, 0, 1 };
   t.vkCmdSetViewport(cb, 0, 1, &vfull);
   t.vkCmdSetScissor(cb, 0, 1, &full);
   t.vkCmdDraw(cb, 32, 1, 0, 0);
   vkt_end_render(&t, cb, &tg);
   vkt_submit(&t, cb);
   checks++;

   if (t.gpu) {
      const uint32_t *px = tg.rb.map;
      /* plain.vert: y = (instance + 0.5) / 4 - 1 = -0.875 -> row 2 */
      for (uint32_t y = 0; y < H; y++)
         for (uint32_t x = 0; x < W; x++) {
            uint32_t i = (y >= 16) * 2 + (x >= 16);
            uint32_t e[4] = { i + 1, 250 + 100 * i, i, 1 };
            if (i == 3 && x >= 24)
               e[0] = e[1] = e[2] = e[3] = G;
            /* plain.vert spreads its 32 points over 16 pixels of this
             * 32-wide target: point 2x + 1 is the last one at pixel x */
            const uint32_t *p = &px[(y * W + x) * 4];
            /* ... at y = 2.0, the edge between rows 1 and 2: exactly one
             * of the two rows has the point (rasterization tie rule), the
             * other keeps the quad */
            if ((y == 1 || y == 2) && x < 16) {
               const uint32_t pt[4] = { 2 * x + 1, 0, 77, 0 };
               const int here = !memcmp(&px[(1 * W + x) * 4], pt, 16) ? 1 : 2;
               if (y == here)
                  memcpy(e, pt, 16);
            }
            checks++;
            VKT_CHECK(!memcmp(p, e, 16), "pixel %u,%u = %u %u %u %x expected %u %u %u %x", x, y,
                      p[0], p[1], p[2], p[3], e[0], e[1], e[2], e[3]);
         }
   }
   /* Vertex shader viewports: the same four quadrants, no geometry shader */
   VkPipeline vp = pipe(&t, l, 2, 4);
   struct vkt_target tg2 = vkt_target(&t, W, H, VK_FORMAT_R32G32B32A32_UINT, 16);
   cb = vkt_begin(&t);
   vkt_begin_render(&t, cb, &tg2, &clear);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vp);
   t.vkCmdSetViewport(cb, 0, 2, v01);
   t.vkCmdSetViewport(cb, 2, 2, v23);
   t.vkCmdSetScissor(cb, 0, 1, &full);
   t.vkCmdSetScissor(cb, 1, 3, sc);
   t.vkCmdDraw(cb, 24, 1, 0, 0);
   vkt_end_render(&t, cb, &tg2);
   vkt_submit(&t, cb);
   checks++;
   if (t.gpu) {
      const uint32_t *px = tg2.rb.map;
      for (uint32_t y = 0; y < H; y++)
         for (uint32_t x = 0; x < W; x++) {
            uint32_t i = (y >= 16) * 2 + (x >= 16);
            uint32_t e[4] = { i + 1, 250 + 100 * i, i, 1 };
            if (i == 3 && x >= 24)
               e[0] = e[1] = e[2] = e[3] = G;
            const uint32_t *p = &px[(y * W + x) * 4];
            checks++;
            VKT_CHECK(!memcmp(p, e, 16), "vs-viewport pixel %u,%u = %u %u %u %x expected %u %u %u %x", x, y,
                      p[0], p[1], p[2], p[3], e[0], e[1], e[2], e[3]);
         }
   }
   return vkt_done(&t, "mviewport", checks);
}

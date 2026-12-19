/* VK_EXT_extended_dynamic_state3 subset check: one pipeline with dynamic
 * polygon mode, provoking vertex and colour write mask; cells 0-4 of a 128x16
 * target: fill, line, point, provoking last, write mask R|A.
 *   eds3 ICD SPV_DIR   (VKT_GPU=1 checks pixel counts and colours)
 */
#include "vkt.h"
#define W 128
#define H 16

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceProvokingVertexFeaturesEXT pv = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT };
   VkPhysicalDeviceExtendedDynamicState3FeaturesEXT e3 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT, .pNext = &pv };
   const char *exts[] = { "VK_EXT_extended_dynamic_state3", "VK_EXT_provoking_vertex" };
   vkt_init(&t, argc, argv, &e3, exts, 2);
   int checks = 1;
   VKT_CHECK(e3.extendedDynamicState3PolygonMode && e3.extendedDynamicState3ProvokingVertexMode &&
             e3.extendedDynamicState3ColorWriteMask && e3.extendedDynamicState3SampleMask &&
             e3.extendedDynamicState3LineRasterizationMode, "features");
   PFN_vkCmdSetPolygonModeEXT setpm = (PFN_vkCmdSetPolygonModeEXT)t.gipa(t.inst, "vkCmdSetPolygonModeEXT");
   PFN_vkCmdSetProvokingVertexModeEXT setpv =
      (PFN_vkCmdSetProvokingVertexModeEXT)t.gipa(t.inst, "vkCmdSetProvokingVertexModeEXT");
   PFN_vkCmdSetColorWriteMaskEXT setwm = (PFN_vkCmdSetColorWriteMaskEXT)t.gipa(t.inst, "vkCmdSetColorWriteMaskEXT");
   VKT_CHECK(setpm && setpv && setwm, "entry points");
   VkFormat fmt = VK_FORMAT_R32G32B32A32_UINT;
   VkPipelineLayout lay = vkt_empty_layout(&t);
   VkPipelineShaderStageCreateInfo st[2] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vkt_shader(&t, "eds3.vert"), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = vkt_shader(&t, "passu4.frag"), .pName = "main" } };
   VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
   VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
   VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
   VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1 };
   VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1 };
   VkPipelineColorBlendAttachmentState cba = { .colorWriteMask = 0xf };
   VkPipelineColorBlendStateCreateInfo cbs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba };
   VkDynamicState ds[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_POLYGON_MODE_EXT,
                           VK_DYNAMIC_STATE_PROVOKING_VERTEX_MODE_EXT, VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT,
                           VK_DYNAMIC_STATE_SAMPLE_MASK_EXT };
   VkPipelineDynamicStateCreateInfo dyn = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 6, .pDynamicStates = ds };
   VkPipelineRenderingCreateInfo rci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt };
   VkGraphicsPipelineCreateInfo gci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &rci, .stageCount = 2, .pStages = st,
      .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vps, .pRasterizationState = &rs, .pMultisampleState = &ms,
      .pColorBlendState = &cbs, .pDynamicState = &dyn, .layout = lay };
   VkPipeline pipe; VKR(t.vkCreateGraphicsPipelines(t.dev, VK_NULL_HANDLE, 1, &gci, NULL, &pipe));
   struct vkt_target tg = vkt_target(&t, W, H, fmt, 16);

   VkCommandBuffer cb = vkt_begin(&t);
   VkClearColorValue clear = { .uint32 = { 0, 0, 0, 0 } };
   vkt_begin_render(&t, cb, &tg, &clear);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   PFN_vkCmdSetSampleMaskEXT setsm = (PFN_vkCmdSetSampleMaskEXT)t.gipa(t.inst, "vkCmdSetSampleMaskEXT");
   VkSampleMask sm = ~0u; setsm(cb, VK_SAMPLE_COUNT_1_BIT, &sm);
   VkColorComponentFlags all = 0xf, ra = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_A_BIT;
   uint32_t cell;
   const VkPolygonMode modes[3] = { VK_POLYGON_MODE_FILL, VK_POLYGON_MODE_LINE, VK_POLYGON_MODE_POINT };
   setpv(cb, VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT);
   setwm(cb, 0, 1, &all);
   for (cell = 0; cell < 3; cell++) {
      setpm(cb, modes[cell]);
      t.vkCmdPushConstants(cb, lay, VK_SHADER_STAGE_ALL, 0, 4, &cell);
      t.vkCmdDraw(cb, 3, 1, 0, 0);
   }
   setpm(cb, VK_POLYGON_MODE_FILL);
   setpv(cb, VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT);
   cell = 3; t.vkCmdPushConstants(cb, lay, VK_SHADER_STAGE_ALL, 0, 4, &cell);
   t.vkCmdDraw(cb, 3, 1, 0, 0);
   setpv(cb, VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT);
   setwm(cb, 0, 1, &ra);
   cell = 4; t.vkCmdPushConstants(cb, lay, VK_SHADER_STAGE_ALL, 0, 4, &cell);
   t.vkCmdDraw(cb, 3, 1, 0, 0);
   vkt_end_render(&t, cb, &tg);
   if (!t.gpu) {
      VKR(t.vkEndCommandBuffer(cb));
      printf("RECORDED eds3 (no GPU: pixels not checked)\n");
      return vkt_done(&t, "eds3", checks);
   }
   vkt_submit(&t, cb);
   const uint32_t *px = tg.rb.map;
   int count[8] = { 0 }, bad[8] = { 0 };
   for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++) {
         const uint32_t *p = px + (y * W + x) * 4;
         int c = x / 16;
         if (!p[0] && !p[1] && !p[2] && !p[3]) continue;
         count[c]++;
         uint32_t e[4] = { 10, 11, 12, 13 };
         if (c == 3) { e[0] = 30; e[1] = 31; e[2] = 32; e[3] = 33; }
         if (c == 4) { e[1] = 0; e[2] = 0; }
         if (memcmp(p, e, 16)) bad[c]++;
      }
   printf("cells: fill %d line %d point %d last %d mask %d\n", count[0], count[1], count[2], count[3], count[4]);
   checks += 8;
   VKT_CHECK(count[0] > 60, "fill covers %d pixels", count[0]);
   VKT_CHECK(count[1] > 20 && count[1] < count[0], "line covers %d pixels (fill %d)", count[1], count[0]);
   VKT_CHECK(count[2] == 3, "point mode covers %d pixels", count[2]);
   VKT_CHECK(count[3] == count[0] && count[4] == count[0], "cells 3/4 cover %d/%d (fill %d)", count[3], count[4], count[0]);
   for (int c = 0; c < 5; c++) VKT_CHECK(!bad[c], "cell %d: %d pixels with the wrong colour", c, bad[c]);
   return vkt_done(&t, "eds3", checks);
}

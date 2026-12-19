/* Hardware PRIMITIVE_COUNTS_FEEDBACK probe (run with V3DV_PRIMCOUNT_PROBE=1
 * on a kit built with probes/primcount-probe.patch). Each draw is its own
 * render pass, so its own job; the driver prints the 8 dwords of op 0 and
 * op 1 at the end of every job. Expected primitives per job:
 *  J0 warm-up: triangle list, 3 vertices                     -> 1
 *  J1 triangle list, 6 vertices x 2 instances                -> 4
 *  J2 geometry shader, 1 triangle in, 2 triangles out        -> in 1, out 2
 *  J3 tessellation (pstess T0 levels), 5 patches             -> 26 triangles
 *  J4 indexed strip with restart: 0 1 2 3 R 0 1 2            -> 3
 *  J5 triangle list, 9 vertices, rasterizer discard          -> 3
 *  J6 point list, 5 vertices                                 -> 5
 *   primprobe ICD SPV_DIR       (VKT_GPU=1 submits)
 */
#include "vkt.h"

static VkPipeline pipe(struct vkt *t, VkPipelineLayout l, VkPrimitiveTopology topo, const char *gs,
                       int tess, int discard, int restart)
{
   VkFormat fmt = VK_FORMAT_R8G8B8A8_UNORM;
   int table = 0;
   VkSpecializationMapEntry me = { 0, 0, 4 };
   VkSpecializationInfo si = { 1, &me, 4, &table };
   VkPipelineShaderStageCreateInfo st[4];
   uint32_t n = 0;
   st[n++] = (VkPipelineShaderStageCreateInfo){ .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vkt_shader(t, tess ? "pst.vert" : "pstats.vert"), .pName = "main" };
   if (tess) {
      st[n++] = (VkPipelineShaderStageCreateInfo){ .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, .module = vkt_shader(t, "pst.tesc"), .pName = "main",
         .pSpecializationInfo = &si };
      st[n++] = (VkPipelineShaderStageCreateInfo){ .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, .module = vkt_shader(t, "pst_tri.tese"), .pName = "main" };
   }
   if (gs)
      st[n++] = (VkPipelineShaderStageCreateInfo){ .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_GEOMETRY_BIT, .module = vkt_shader(t, gs), .pName = "main" };
   st[n++] = (VkPipelineShaderStageCreateInfo){ .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = vkt_shader(t, "pstats.frag"), .pName = "main" };
   VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
   VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = tess ? VK_PRIMITIVE_TOPOLOGY_PATCH_LIST : topo, .primitiveRestartEnable = restart };
   VkPipelineTessellationStateCreateInfo ts = { .sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO,
      .patchControlPoints = 3 };
   VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1, .scissorCount = 1 };
   VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .rasterizerDiscardEnable = discard, .lineWidth = 1 };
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
      .stageCount = n, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia,
      .pTessellationState = tess ? &ts : NULL, .pViewportState = &vps, .pRasterizationState = &rs,
      .pMultisampleState = &ms, .pColorBlendState = &cbs, .pDynamicState = &dyn, .layout = l };
   VkPipeline p; VKR(t->vkCreateGraphicsPipelines(t->dev, VK_NULL_HANDLE, 1, &gci, NULL, &p));
   return p;
}

static void pass(struct vkt *t, VkCommandBuffer cb, struct vkt_target *tg, VkPipeline p)
{
   VkRenderingAttachmentInfo ca = { .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = tg->view,
      .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE };
   VkRenderingInfo ri = { .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = { { 0, 0 }, { tg->w, tg->h } },
      .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ca };
   t->vkCmdBeginRendering(cb, &ri);
   VkViewport vp = { 0, 0, (float)tg->w, (float)tg->h, 0, 1 };
   VkRect2D sc = { { 0, 0 }, { tg->w, tg->h } };
   t->vkCmdSetViewport(cb, 0, 1, &vp);
   t->vkCmdSetScissor(cb, 0, 1, &sc);
   t->vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
}

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   PFN_vkCmdBindIndexBuffer bind_ib = (PFN_vkCmdBindIndexBuffer)t.gipa(t.inst, "vkCmdBindIndexBuffer");
   PFN_vkCmdDrawIndexed draw_ix = (PFN_vkCmdDrawIndexed)t.gipa(t.inst, "vkCmdDrawIndexed");
   VkPipelineLayout lay = vkt_empty_layout(&t);
   const VkPrimitiveTopology TL = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
   VkPipeline p_tri = pipe(&t, lay, TL, NULL, 0, 0, 0);
   VkPipeline p_gs = pipe(&t, lay, TL, "pp.geom", 0, 0, 0);
   VkPipeline p_tess = pipe(&t, lay, TL, NULL, 1, 0, 0);
   VkPipeline p_strip = pipe(&t, lay, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, NULL, 0, 0, 1);
   VkPipeline p_disc = pipe(&t, lay, TL, NULL, 0, 1, 0);
   VkPipeline p_pts = pipe(&t, lay, VK_PRIMITIVE_TOPOLOGY_POINT_LIST, NULL, 0, 0, 0);
   struct vkt_target tg = vkt_target(&t, 16, 16, VK_FORMAT_R8G8B8A8_UNORM, 4);
   struct vkt_buf ib = vkt_buffer(&t, 64, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
   const uint32_t idx[8] = { 0, 1, 2, 3, 0xffffffffu, 0, 1, 2 };
   memcpy(ib.map, idx, sizeof(idx));

   VkCommandBuffer cb = vkt_begin(&t);
   VkImageMemoryBarrier imb = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .image = tg.img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &imb);
   pass(&t, cb, &tg, p_tri);   t.vkCmdDraw(cb, 3, 1, 0, 0);  t.vkCmdEndRendering(cb);
   pass(&t, cb, &tg, p_tri);   t.vkCmdDraw(cb, 6, 2, 0, 0);  t.vkCmdEndRendering(cb);
   pass(&t, cb, &tg, p_gs);    t.vkCmdDraw(cb, 3, 1, 0, 0);  t.vkCmdEndRendering(cb);
   pass(&t, cb, &tg, p_tess);  t.vkCmdDraw(cb, 15, 1, 0, 0); t.vkCmdEndRendering(cb);
   pass(&t, cb, &tg, p_strip); bind_ib(cb, ib.b, 0, VK_INDEX_TYPE_UINT32); draw_ix(cb, 8, 1, 0, 0, 0); t.vkCmdEndRendering(cb);
   pass(&t, cb, &tg, p_disc);  t.vkCmdDraw(cb, 9, 1, 0, 0);  t.vkCmdEndRendering(cb);
   pass(&t, cb, &tg, p_pts);   t.vkCmdDraw(cb, 5, 1, 0, 0);  t.vkCmdEndRendering(cb);
   if (!t.gpu) {
      VKR(t.vkEndCommandBuffer(cb));
      printf("RECORDED primprobe (no GPU)\n");
      return vkt_done(&t, "primprobe", 1);
   }
   vkt_submit(&t, cb);
   printf("EXPECT J0 1, J1 4, J2 in 1 out 2, J3 26, J4 3, J5 3, J6 5 (PRIMCOUNT lines on stderr at exit)\n");
   return vkt_done(&t, "primprobe", 1);
}

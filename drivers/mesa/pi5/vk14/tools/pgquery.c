/* VK_EXT_primitives_generated_query (stream 0, on the statistics counters):
 *  q0 triangle list, 6 vertices                         -> 2
 *  q1 triangle list, 9 vertices, rasterizer discard     -> 3
 *  q2 geometry shader, 1 triangle in, 2 out             -> 2
 *  q3 tessellation (pstess T0 levels), 5 patches        -> 26
 *  q4 q0 again through vkCmdBeginQueryIndexedEXT index 0 -> 2
 * A draw outside a query is not counted. Results by vkGetQueryPoolResults
 * and vkCmdCopyQueryPoolResults (64-bit, with availability).
 *   pgquery ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#define NQ 5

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

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDevicePrimitivesGeneratedQueryFeaturesEXT pgf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIMITIVES_GENERATED_QUERY_FEATURES_EXT };
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &pgf };
   PFN_vkGetPhysicalDeviceFeatures2 gf2 = (PFN_vkGetPhysicalDeviceFeatures2)t.gipa(t.inst, "vkGetPhysicalDeviceFeatures2");
   gf2(t.pd, &f2);
   checks += 3;
   VKT_CHECK(pgf.primitivesGeneratedQuery, "primitivesGeneratedQuery false");
   VKT_CHECK(pgf.primitivesGeneratedQueryWithRasterizerDiscard, "WithRasterizerDiscard false");
   VKT_CHECK(!pgf.primitivesGeneratedQueryWithNonZeroStreams, "WithNonZeroStreams true (stream 0 only)");
   PFN_vkCmdBeginQueryIndexedEXT bqi = (PFN_vkCmdBeginQueryIndexedEXT)t.gipa(t.inst, "vkCmdBeginQueryIndexedEXT");
   PFN_vkCmdEndQueryIndexedEXT eqi = (PFN_vkCmdEndQueryIndexedEXT)t.gipa(t.inst, "vkCmdEndQueryIndexedEXT");
   VkQueryPoolCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                                 .queryType = VK_QUERY_TYPE_PRIMITIVES_GENERATED_EXT, .queryCount = NQ };
   VkQueryPool qp; VKR(t.vkCreateQueryPool(t.dev, &qci, NULL, &qp));
   VkPipelineLayout lay = vkt_empty_layout(&t);
   const VkPrimitiveTopology TL = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
   VkPipeline p_tri = pipe(&t, lay, TL, NULL, 0, 0, 0);
   VkPipeline p_disc = pipe(&t, lay, TL, NULL, 0, 1, 0);
   VkPipeline p_gs = pipe(&t, lay, TL, "pp.geom", 0, 0, 0);
   VkPipeline p_tess = pipe(&t, lay, TL, NULL, 1, 0, 0);
   struct vkt_target tg = vkt_target(&t, 16, 16, VK_FORMAT_R8G8B8A8_UNORM, 4);
   struct vkt_buf res = vkt_buffer(&t, NQ * 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   memset(res.map, 0xee, NQ * 16);

   VkCommandBuffer cb = vkt_begin(&t);
   t.vkCmdResetQueryPool(cb, qp, 0, NQ);
   VkClearColorValue clear = { .float32 = { 0, 0, 0, 0 } };
   vkt_begin_render(&t, cb, &tg, &clear);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p_tri);
   t.vkCmdDraw(cb, 3, 1, 0, 0); /* not in a query */
   t.vkCmdBeginQuery(cb, qp, 0, 0); t.vkCmdDraw(cb, 6, 1, 0, 0); t.vkCmdEndQuery(cb, qp, 0);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p_disc);
   t.vkCmdBeginQuery(cb, qp, 1, 0); t.vkCmdDraw(cb, 9, 1, 0, 0); t.vkCmdEndQuery(cb, qp, 1);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p_gs);
   t.vkCmdBeginQuery(cb, qp, 2, 0); t.vkCmdDraw(cb, 3, 1, 0, 0); t.vkCmdEndQuery(cb, qp, 2);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p_tess);
   t.vkCmdBeginQuery(cb, qp, 3, 0); t.vkCmdDraw(cb, 15, 1, 0, 0); t.vkCmdEndQuery(cb, qp, 3);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p_tri);
   if (bqi && eqi) {
      bqi(cb, qp, 4, 0, 0); t.vkCmdDraw(cb, 6, 1, 0, 0); eqi(cb, qp, 4, 0);
   } else {
      t.vkCmdBeginQuery(cb, qp, 4, 0); t.vkCmdDraw(cb, 6, 1, 0, 0); t.vkCmdEndQuery(cb, qp, 4);
   }
   vkt_end_render(&t, cb, &tg);
   t.vkCmdCopyQueryPoolResults(cb, qp, 0, NQ, res.b, 0, 16,
                               VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   if (!t.gpu) {
      VKR(t.vkEndCommandBuffer(cb));
      printf("RECORDED pgquery (no GPU: counts not checked)\n");
      return vkt_done(&t, "pgquery", checks);
   }
   vkt_submit(&t, cb);
   const uint64_t e[NQ] = { 2, 3, 2, 26, 2 };
   uint64_t got[NQ];
   checks++;
   VKT_CHECK(t.vkGetQueryPoolResults(t.dev, qp, 0, NQ, sizeof(got), got, 8,
                                     VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS, "results");
   const uint64_t *c = res.map;
   for (int q = 0; q < NQ; q++) {
      printf("Q%d generated %llu copy %llu avail %llu\n", q, (unsigned long long)got[q],
             (unsigned long long)c[2 * q], (unsigned long long)c[2 * q + 1]);
      checks += 3;
      VKT_CHECK(got[q] == e[q], "q%d = %llu expected %llu", q, (unsigned long long)got[q], (unsigned long long)e[q]);
      VKT_CHECK(c[2 * q] == e[q], "copy q%d = %llu expected %llu", q, (unsigned long long)c[2 * q], (unsigned long long)e[q]);
      VKT_CHECK(c[2 * q + 1] == 1, "copy q%d availability %llu", q, (unsigned long long)c[2 * q + 1]);
   }
   return vkt_done(&t, "pgquery", checks);
}

/* Pipeline statistics with tessellation (no geometry shader). One query per
 * pipeline; the TCS sets the levels of each patch from a table:
 *  T0 triangles, equal: (inner; outer) 1;1,1,1 -> 1, 3;3,3,3 -> 13,
 *     1;2,1,1 -> 4 (inner 1 counts as 2), 4;0,4,4 -> discarded,
 *     2.5;1.2,1,1 -> 8                                         = 26
 *  T1 quads, fractional odd: 1,1;1,1,1,1 -> 2, 2,2;2,2,2,2 -> 18,
 *     1,1;1,1,1,2 -> 12 (inner 1 counts as 3)                  = 32
 *  T2 quads, fractional even: 1,1;1,1,1,1 -> 8, 3,5;3,3,3,3 -> 44 = 52
 *  T3 isolines: 1,1 -> 1, 3,4 -> 12, 2.2,0 -> discarded         = 13
 *  T4 triangles, point mode: 3;3,3,3 -> 12 points, 1;1,1,1 -> 3 = 15
 * Checked: input assembly vertices and primitives (3 control points a
 * patch), vertex shader invocations, control shader patches, clipping
 * invocations and primitives (the tessellator's output), no geometry
 * shader counts; evaluation invocations must be non-zero.
 *   pstess ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#define NS 11
#define NT 5

static const char *names[NS] = { "ia_vertices", "ia_primitives", "vs_invocations", "gs_invocations",
   "gs_primitives", "clipping_invocations", "clipping_primitives", "fs_invocations",
   "tcs_patches", "tes_invocations", "cs_invocations" };
static const char *tes[NT] = { "pst_tri.tese", "pst_qodd.tese", "pst_qeven.tese", "pst_iso.tese", "pst_pt.tese" };
static const uint32_t patches[NT] = { 5, 3, 2, 3, 2 };
static const uint32_t prims[NT] = { 26, 32, 52, 13, 15 };

static VkPipeline pipe(struct vkt *t, VkPipelineLayout l, int table)
{
   VkFormat fmt = VK_FORMAT_R8G8B8A8_UNORM;
   VkSpecializationMapEntry me = { 0, 0, 4 };
   VkSpecializationInfo si = { 1, &me, 4, &table };
   VkPipelineShaderStageCreateInfo st[4] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
        .module = vkt_shader(t, "pst.vert"), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
        .module = vkt_shader(t, "pst.tesc"), .pName = "main", .pSpecializationInfo = &si },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
        .module = vkt_shader(t, tes[table]), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
        .module = vkt_shader(t, "pstats.frag"), .pName = "main" } };
   VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
   VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST };
   VkPipelineTessellationStateCreateInfo ts = { .sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO,
      .patchControlPoints = 3 };
   VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1, .scissorCount = 1 };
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
      .stageCount = 4, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pTessellationState = &ts,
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
   VkPhysicalDeviceFeatures f;
   t.vkGetPhysicalDeviceFeatures(t.pd, &f);
   checks++;
   VKT_CHECK(f.pipelineStatisticsQuery && f.tessellationShader, "pipelineStatisticsQuery or tessellationShader false");
   VkQueryPoolCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS,
                                 .queryCount = NT, .pipelineStatistics = (1u << NS) - 1 };
   VkQueryPool qp; VKR(t.vkCreateQueryPool(t.dev, &qci, NULL, &qp));
   VkPipelineLayout lay = vkt_empty_layout(&t);
   VkPipeline p[NT];
   for (int i = 0; i < NT; i++)
      p[i] = pipe(&t, lay, i);
   struct vkt_target tg = vkt_target(&t, 16, 16, VK_FORMAT_R8G8B8A8_UNORM, 4);

   VkCommandBuffer cb = vkt_begin(&t);
   t.vkCmdResetQueryPool(cb, qp, 0, NT);
   VkClearColorValue clear = { .float32 = { 0, 0, 0, 0 } };
   vkt_begin_render(&t, cb, &tg, &clear);
   for (int i = 0; i < NT; i++) {
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p[i]);
      t.vkCmdBeginQuery(cb, qp, i, 0);
      t.vkCmdDraw(cb, 3 * patches[i], 1, 0, 0);
      t.vkCmdEndQuery(cb, qp, i);
   }
   vkt_end_render(&t, cb, &tg);
   if (!t.gpu) {
      VKR(t.vkEndCommandBuffer(cb));
      printf("RECORDED pstess (no GPU: counts not checked)\n");
      return vkt_done(&t, "pstess", checks);
   }
   vkt_submit(&t, cb);

   uint64_t got[NT][NS];
   checks++;
   VKT_CHECK(t.vkGetQueryPoolResults(t.dev, qp, 0, NT, sizeof(got), got, NS * 8,
                                     VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS, "results");
   for (int q = 0; q < NT; q++) {
      const uint64_t e[NS] = { 3 * patches[q], patches[q], 3 * patches[q], 0, 0, prims[q], prims[q], ~0ull,
                               patches[q], ~0ull, 0 };
      for (int i = 0; i < NS; i++) {
         printf("T%d %s %llu\n", q, names[i], (unsigned long long)got[q][i]);
         if (e[i] == ~0ull)
            continue;
         checks++;
         VKT_CHECK(got[q][i] == e[i], "T%d %s = %llu expected %llu", q, names[i],
                   (unsigned long long)got[q][i], (unsigned long long)e[i]);
      }
      checks++;
      VKT_CHECK(got[q][9] > 0, "T%d tes_invocations 0", q);
   }
   return vkt_done(&t, "pstess", checks);
}

/* Pipeline statistics in secondary command buffers (inherited pipelineStatistics).
 *  A: a secondary (no render pass) that dispatches 3 workgroups of 8.
 *  B: a render-pass-continue secondary (dynamic rendering) that draws a
 *     triangle covering a 16x16 target, 2 instances.
 *  q0: A executed twice           -> cs 48
 *      A executed with no query    (its counts must not leak into q1)
 *  q1: A executed once            -> cs 24
 *  q2: B inside the render pass, query begun and ended inside it
 *                                 -> as pstats q0
 *  q3: same render pass, B executed with no query active, then a query
 *      around a second B          -> as q2 (no leak from the first B)
 *   pstats2 ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#define NS 11

static const char *names[NS] = { "ia_vertices", "ia_primitives", "vs_invocations", "gs_invocations",
   "gs_primitives", "clipping_invocations", "clipping_primitives", "fs_invocations",
   "tcs_patches", "tes_invocations", "cs_invocations" };

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   PFN_vkCmdExecuteCommands exec = (PFN_vkCmdExecuteCommands)t.gipa(t.inst, "vkCmdExecuteCommands");
   const uint32_t all = (1u << NS) - 1;
   VkQueryPoolCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS,
                                 .queryCount = 4, .pipelineStatistics = all };
   VkQueryPool qp; VKR(t.vkCreateQueryPool(t.dev, &qci, NULL, &qp));

   VkFormat fmt = VK_FORMAT_R8G8B8A8_UNORM;
   VkPipelineLayout lay = vkt_empty_layout(&t);
   VkPipeline gp = vkt_graphics(&t, "pstats.vert", "pstats.frag", VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, fmt, lay);
   struct vkt_target tg = vkt_target(&t, 16, 16, fmt, 4);
   struct vkt_buf cbuf = vkt_buffer(&t, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(cbuf.map, 0, 64);
   struct vkt_compute cp = vkt_compute(&t, "pstats.comp", &cbuf, 1);

   VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = t.pool,
                                       .level = VK_COMMAND_BUFFER_LEVEL_SECONDARY, .commandBufferCount = 2 };
   VkCommandBuffer sec[2]; VKR(t.vkAllocateCommandBuffers(t.dev, &cai, sec));

   /* A */
   VkCommandBufferInheritanceInfo ia = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO, .pipelineStatistics = all };
   VkCommandBufferBeginInfo ba = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT, .pInheritanceInfo = &ia };
   VKR(t.vkBeginCommandBuffer(sec[0], &ba));
   t.vkCmdBindPipeline(sec[0], VK_PIPELINE_BIND_POINT_COMPUTE, cp.p);
   t.vkCmdBindDescriptorSets(sec[0], VK_PIPELINE_BIND_POINT_COMPUTE, cp.l, 0, 1, &cp.s, 0, NULL);
   t.vkCmdDispatch(sec[0], 3, 1, 1);
   VKR(t.vkEndCommandBuffer(sec[0]));

   /* B */
   VkCommandBufferInheritanceRenderingInfo ir = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO,
      .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
   VkCommandBufferInheritanceInfo ib = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO, .pNext = &ir,
                                         .pipelineStatistics = all };
   VkCommandBufferBeginInfo bb = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT | VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT, .pInheritanceInfo = &ib };
   VKR(t.vkBeginCommandBuffer(sec[1], &bb));
   VkViewport vp = { 0, 0, 16, 16, 0, 1 };
   VkRect2D sc = { { 0, 0 }, { 16, 16 } };
   t.vkCmdSetViewport(sec[1], 0, 1, &vp);
   t.vkCmdSetScissor(sec[1], 0, 1, &sc);
   t.vkCmdBindPipeline(sec[1], VK_PIPELINE_BIND_POINT_GRAPHICS, gp);
   t.vkCmdDraw(sec[1], 3, 2, 0, 0);
   VKR(t.vkEndCommandBuffer(sec[1]));

   VkCommandBuffer cb = vkt_begin(&t);
   t.vkCmdResetQueryPool(cb, qp, 0, 4);
   t.vkCmdBeginQuery(cb, qp, 0, 0);
   exec(cb, 1, &sec[0]);
   exec(cb, 1, &sec[0]);
   t.vkCmdEndQuery(cb, qp, 0);
   exec(cb, 1, &sec[0]);
   t.vkCmdBeginQuery(cb, qp, 1, 0);
   exec(cb, 1, &sec[0]);
   t.vkCmdEndQuery(cb, qp, 1);

   VkImageMemoryBarrier imb = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .image = tg.img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &imb);
   VkRenderingAttachmentInfo ca = { .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = tg.view,
      .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE };
   VkRenderingInfo ri = { .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .flags = VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT,
      .renderArea = { { 0, 0 }, { 16, 16 } }, .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ca };
   t.vkCmdBeginRendering(cb, &ri);
   t.vkCmdBeginQuery(cb, qp, 2, 0);
   exec(cb, 1, &sec[1]);
   t.vkCmdEndQuery(cb, qp, 2);
   exec(cb, 1, &sec[1]);
   t.vkCmdBeginQuery(cb, qp, 3, 0);
   exec(cb, 1, &sec[1]);
   t.vkCmdEndQuery(cb, qp, 3);
   t.vkCmdEndRendering(cb);
   if (!t.gpu) {
      VKR(t.vkEndCommandBuffer(cb));
      printf("RECORDED pstats2 (no GPU: counts not checked)\n");
      return vkt_done(&t, "pstats2", checks);
   }
   vkt_submit(&t, cb);

   const uint64_t gfx[NS] = { 6, 2, 6, 0, 0, 2, 2, 512, 0, 0, 0 };
   uint64_t e[4][NS] = { { 0 } };
   e[0][10] = 48; e[1][10] = 24;
   memcpy(e[2], gfx, sizeof(gfx)); memcpy(e[3], gfx, sizeof(gfx));
   uint64_t got[4][NS];
   checks++;
   VKT_CHECK(t.vkGetQueryPoolResults(t.dev, qp, 0, 4, sizeof(got), got, NS * 8,
                                     VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS, "results");
   for (int q = 0; q < 4; q++)
      for (int i = 0; i < NS; i++) {
         printf("Q%d %s %llu\n", q, names[i], (unsigned long long)got[q][i]);
         checks++;
         VKT_CHECK(got[q][i] == e[q][i], "q%d %s = %llu expected %llu", q, names[i],
                   (unsigned long long)got[q][i], (unsigned long long)e[q][i]);
      }
   checks++;
   VKT_CHECK(((uint32_t *)cbuf.map)[0] == 4 * 24, "compute ran %u invocations, expected 96", ((uint32_t *)cbuf.map)[0]);
   return vkt_done(&t, "pstats2", checks);
}

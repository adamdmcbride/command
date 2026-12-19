/* pipelineStatisticsQuery: a pool with all eleven statistics.
 *  q0: a triangle covering a 16x16 target, 2 instances (vkCmdDraw)
 *  q1: the same through vkCmdDrawIndirect
 *  q2: vkCmdDispatch of 3 workgroups of 8 (a dispatch before the query is
 *      not counted)
 * Results by vkGetQueryPoolResults (64-bit, wait) and by
 * vkCmdCopyQueryPoolResults (64-bit with availability) must match the counts.
 *   pstats ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#define NS 11
#define STRIDE ((NS + 1) * 8)

static const char *names[NS] = { "ia_vertices", "ia_primitives", "vs_invocations", "gs_invocations",
   "gs_primitives", "clipping_invocations", "clipping_primitives", "fs_invocations",
   "tcs_patches", "tes_invocations", "cs_invocations" };

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   VkPhysicalDeviceFeatures f;
   t.vkGetPhysicalDeviceFeatures(t.pd, &f);
   checks++;
   VKT_CHECK(f.pipelineStatisticsQuery, "pipelineStatisticsQuery false");

   VkQueryPoolCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS,
                                 .queryCount = 4, .pipelineStatistics = (1u << NS) - 1 };
   VkQueryPool qp; VKR(t.vkCreateQueryPool(t.dev, &qci, NULL, &qp));

   VkFormat fmt = VK_FORMAT_R8G8B8A8_UNORM;
   VkPipelineLayout lay = vkt_empty_layout(&t);
   VkPipeline gp = vkt_graphics(&t, "pstats.vert", "pstats.frag", VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, fmt, lay);
   struct vkt_target tg = vkt_target(&t, 16, 16, fmt, 4);
   struct vkt_buf cbuf = vkt_buffer(&t, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_compute cp = vkt_compute(&t, "pstats.comp", &cbuf, 1);
   struct vkt_buf ind = vkt_buffer(&t, 64, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
   uint32_t *iw = ind.map; iw[0] = 3; iw[1] = 2; iw[2] = 0; iw[3] = 0;
   struct vkt_buf res = vkt_buffer(&t, 4 * STRIDE, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(res.map, 0xee, 4 * STRIDE);
   memset(cbuf.map, 0, 64);

   VkCommandBuffer cb = vkt_begin(&t);
   t.vkCmdResetQueryPool(cb, qp, 0, 4);
   VkClearColorValue clear = { .float32 = { 0, 0, 0, 0 } };
   vkt_begin_render(&t, cb, &tg, &clear);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gp);
   t.vkCmdBeginQuery(cb, qp, 0, 0);
   t.vkCmdDraw(cb, 3, 2, 0, 0);
   t.vkCmdEndQuery(cb, qp, 0);
   t.vkCmdDraw(cb, 3, 1, 0, 0); /* not in a query */
   t.vkCmdBeginQuery(cb, qp, 1, 0);
   t.vkCmdDrawIndirect(cb, ind.b, 0, 1, 16);
   t.vkCmdEndQuery(cb, qp, 1);
   vkt_end_render(&t, cb, &tg);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp.p);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp.l, 0, 1, &cp.s, 0, NULL);
   t.vkCmdDispatch(cb, 2, 1, 1); /* not in a query */
   t.vkCmdBeginQuery(cb, qp, 2, 0);
   t.vkCmdDispatch(cb, 3, 1, 1);
   t.vkCmdEndQuery(cb, qp, 2);
   t.vkCmdCopyQueryPoolResults(cb, qp, 0, 3, res.b, 0, STRIDE,
                               VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   if (!t.gpu) {
      VKR(t.vkEndCommandBuffer(cb));
      printf("RECORDED pstats (no GPU: counts not checked)\n");
      return vkt_done(&t, "pstats", checks);
   }
   vkt_submit(&t, cb);

   const uint64_t gfx[NS] = { 6, 2, 6, 0, 0, 2, 2, 512, 0, 0, 0 };
   const uint64_t cs[NS] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 24 };
   uint64_t got[3][NS];
   checks++;
   VKT_CHECK(t.vkGetQueryPoolResults(t.dev, qp, 0, 3, sizeof(got), got, NS * 8,
                                     VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS, "results");
   const uint64_t *cp64 = res.map;
   for (int q = 0; q < 3; q++) {
      const uint64_t *e = q == 2 ? cs : gfx;
      for (int i = 0; i < NS; i++) {
         printf("Q%d %s %llu copy %llu\n", q, names[i], (unsigned long long)got[q][i],
                (unsigned long long)cp64[q * (NS + 1) + i]);
         checks += 2;
         VKT_CHECK(got[q][i] == e[i], "q%d %s = %llu expected %llu", q, names[i],
                   (unsigned long long)got[q][i], (unsigned long long)e[i]);
         VKT_CHECK(cp64[q * (NS + 1) + i] == e[i], "copy q%d %s = %llu expected %llu", q, names[i],
                   (unsigned long long)cp64[q * (NS + 1) + i], (unsigned long long)e[i]);
      }
      checks++;
      VKT_CHECK(cp64[q * (NS + 1) + NS] == 1, "copy q%d availability %llu", q, (unsigned long long)cp64[q * (NS + 1) + NS]);
   }
   checks++;
   VKT_CHECK(((uint32_t *)cbuf.map)[0] == 40, "compute ran %u invocations, expected 40", ((uint32_t *)cbuf.map)[0]);
   return vkt_done(&t, "pstats", checks);
}

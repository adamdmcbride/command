/* VK_EXT_conditional_rendering check: four conditional draws in one render
 * pass (predicate 0 / non-zero, plain / inverted), an unconditional draw after
 * them, and conditional dispatches.
 *   cond ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
/* plain.vert / drawid.vert place vertex v at x = v in a 64-wide target */
#define W 64
#define H 8

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceConditionalRenderingFeaturesEXT cf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CONDITIONAL_RENDERING_FEATURES_EXT };
   const char *ext[] = { "VK_EXT_conditional_rendering" };
   vkt_init(&t, argc, argv, &cf, ext, 1);
   int checks = 0;
   checks++;
   VKT_CHECK(cf.conditionalRendering, "conditionalRendering %d", cf.conditionalRendering);
   PFN_vkCmdBeginConditionalRenderingEXT begin = (void *)t.gipa(t.inst, "vkCmdBeginConditionalRenderingEXT");
   PFN_vkCmdEndConditionalRenderingEXT end = (void *)t.gipa(t.inst, "vkCmdEndConditionalRenderingEXT");
   checks++;
   VKT_CHECK(begin && end, "entrypoints %p %p", begin, end);
   if (!begin || !end)
      return vkt_done(&t, "cond", checks);

   struct vkt_buf pr = vkt_buffer(&t, 64, VK_BUFFER_USAGE_CONDITIONAL_RENDERING_BIT_EXT);
   ((uint32_t *)pr.map)[0] = 0;
   ((uint32_t *)pr.map)[1] = 5;
   struct vkt_buf cnt = vkt_buffer(&t, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   VkPipelineLayout l = vkt_empty_layout(&t);
   VkPipeline p = vkt_graphics(&t, "plain.vert", "passu4.frag", VK_PRIMITIVE_TOPOLOGY_POINT_LIST,
                               VK_FORMAT_R32G32B32A32_UINT, l);
   struct vkt_compute c = vkt_compute(&t, "cond.comp", &cnt, 1);
   struct vkt_target tg = vkt_target(&t, W, H, VK_FORMAT_R32G32B32A32_UINT, 16);
   VkClearColorValue clear = { .uint32 = { 9, 9, 9, 9 } };

   VkCommandBuffer cb = vkt_begin(&t);
   /* conditional dispatches: idx 0 passes (x2), idx 1 fails, idx 2 inverted passes */
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, c.p);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, c.l, 0, 1, &c.s, 0, NULL);
   const struct { uint32_t off, inv, idx, groups; } d[3] = { { 4, 0, 0, 2 }, { 0, 0, 1, 1 }, { 0, 1, 2, 3 } };
   for (int i = 0; i < 3; i++) {
      VkConditionalRenderingBeginInfoEXT bi = { .sType = VK_STRUCTURE_TYPE_CONDITIONAL_RENDERING_BEGIN_INFO_EXT,
         .buffer = pr.b, .offset = d[i].off, .flags = d[i].inv ? VK_CONDITIONAL_RENDERING_INVERTED_BIT_EXT : 0 };
      begin(cb, &bi);
      t.vkCmdPushConstants(cb, c.l, VK_SHADER_STAGE_ALL, 0, 4, &d[i].idx);
      t.vkCmdDispatch(cb, d[i].groups, 1, 1);
      end(cb);
   }
   VkMemoryBarrier hb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &hb, 0, NULL, 0, NULL);

   vkt_begin_render(&t, cb, &tg, &clear);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
   /* instance i lands on row i */
   const struct { uint32_t off, inv; } r[4] = { { 0, 0 }, { 4, 0 }, { 0, 1 }, { 4, 1 } };
   for (uint32_t i = 0; i < 4; i++) {
      VkConditionalRenderingBeginInfoEXT bi = { .sType = VK_STRUCTURE_TYPE_CONDITIONAL_RENDERING_BEGIN_INFO_EXT,
         .buffer = pr.b, .offset = r[i].off, .flags = r[i].inv ? VK_CONDITIONAL_RENDERING_INVERTED_BIT_EXT : 0 };
      begin(cb, &bi);
      VkViewport vp = { 0, 0, W, H, 0, 1 };
      t.vkCmdSetViewport(cb, 0, 1, &vp);
      t.vkCmdDraw(cb, 32, 1, 0, i);
      end(cb);
   }
   t.vkCmdDraw(cb, 32, 1, 0, 4);
   vkt_end_render(&t, cb, &tg);
   vkt_submit(&t, cb);
   checks++;

   if (t.gpu) {
      const uint32_t *n = cnt.map;
      checks++;
      VKT_CHECK(n[0] == 2 && n[1] == 0 && n[2] == 3, "dispatch counts %u %u %u expected 2 0 3", n[0], n[1], n[2]);
      const uint32_t *px = tg.rb.map;
      for (uint32_t y = 0; y < H; y++) {
         const int drawn = y == 1 || y == 2 || y == 4;
         for (uint32_t x = 0; x < W; x++) {
            const uint32_t *q = &px[(y * W + x) * 4];
            uint32_t e[4] = { 9, 9, 9, 9 };
            if (drawn && x < 32) { e[0] = x; e[1] = y; e[2] = 77; e[3] = 0; }
            checks++;
            VKT_CHECK(!memcmp(q, e, 16), "pixel %u,%u = %u %u %u %u", x, y, q[0], q[1], q[2], q[3]);
         }
      }
   }
   return vkt_done(&t, "cond", checks);
}

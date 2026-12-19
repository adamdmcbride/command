/* vkCmdDrawIndirectCount / vkCmdDrawIndexedIndirectCount check (Vulkan 1.2
 * drawIndirectCount). Target 32x8, instance i lands on row i (plain.vert /
 * drawid.vert):
 *   rows 0-3: 4 records, count 3, one packet (plain.vert)       -> rows 0-2
 *   rows 4-7: 4 records, count 9 > max 2, per-draw packets with
 *             gl_DrawID (drawid.vert), indexed                     -> rows 4-5
 *   then count 0: nothing.
 *   drawcount ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
/* plain.vert / drawid.vert place vertex v at x = v in a 64-wide target */
#define W 64
#define H 8

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   VkPhysicalDeviceVulkan12Features f12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f12 };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &f2);
   checks++;
   VKT_CHECK(f12.drawIndirectCount, "drawIndirectCount %d", f12.drawIndirectCount);

   const VkFormat fmt = VK_FORMAT_R32G32B32A32_UINT;
   VkPipelineLayout l = vkt_empty_layout(&t);
   VkPipeline pp = vkt_graphics(&t, "plain.vert", "passu4.frag", VK_PRIMITIVE_TOPOLOGY_POINT_LIST, fmt, l);
   VkPipeline pid = vkt_graphics(&t, "drawid.vert", "passu4.frag", VK_PRIMITIVE_TOPOLOGY_POINT_LIST, fmt, l);
   struct vkt_buf ind = vkt_buffer(&t, 4096, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
   struct vkt_buf cnt = vkt_buffer(&t, 64, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
   struct vkt_buf idx = vkt_buffer(&t, 256, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
   uint32_t *ip = idx.map;
   for (int i = 0; i < 32; i++) ip[i] = i;
   uint32_t *d = ind.map;
   /* non-indexed records at 0, stride 16 */
   for (uint32_t i = 0; i < 4; i++) { d[4 * i + 0] = 32; d[4 * i + 1] = 1; d[4 * i + 2] = 0; d[4 * i + 3] = i; }
   /* indexed records at 1024, stride 1200 (over the packet stride limit) */
   for (uint32_t i = 0; i < 4; i++) {
      uint32_t *r = d + (1024 + 1200 * i) / 4;
      r[0] = 32; r[1] = 1; r[2] = 0; r[3] = 0; r[4] = 4 + i;
   }
   uint32_t *c = cnt.map;
   c[0] = 3; c[1] = 9; c[2] = 0;

   struct vkt_target tg = vkt_target(&t, W, H, fmt, 16);
   VkClearColorValue clear = { .uint32 = { 9, 9, 9, 9 } };
   VkCommandBuffer cb = vkt_begin(&t);
   vkt_begin_render(&t, cb, &tg, &clear);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pp);
   t.vkCmdDrawIndirectCount(cb, ind.b, 0, cnt.b, 0, 4, 16);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pid);
   t.vkCmdBindIndexBuffer(cb, idx.b, 0, VK_INDEX_TYPE_UINT32);
   t.vkCmdDrawIndexedIndirectCount(cb, ind.b, 1024, cnt.b, 4, 2, 1200);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pp);
   t.vkCmdDrawIndirectCount(cb, ind.b, 16, cnt.b, 8, 3, 16);
   vkt_end_render(&t, cb, &tg);
   vkt_submit(&t, cb);
   checks++;

   if (t.gpu) {
      const uint32_t *px = tg.rb.map;
      for (uint32_t y = 0; y < H; y++)
         for (uint32_t x = 0; x < W; x++) {
            uint32_t e[4] = { 9, 9, 9, 9 };
            if (x < 32 && y < 3) { e[0] = x; e[1] = y; e[2] = 77; e[3] = 0; }
            if (x < 32 && (y == 4 || y == 5)) { e[0] = 500 + (y - 4); e[1] = y; e[2] = x; e[3] = 1; }
            const uint32_t *q = &px[(y * W + x) * 4];
            checks++;
            VKT_CHECK(!memcmp(q, e, 16), "pixel %u,%u = %u %u %u %u expected %u %u %u %u", x, y,
                      q[0], q[1], q[2], q[3], e[0], e[1], e[2], e[3]);
         }
   }
   return vkt_done(&t, "drawcount", checks);
}

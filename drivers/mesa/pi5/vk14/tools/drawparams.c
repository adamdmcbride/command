/* shaderDrawParameters + multiDrawIndirect check: BaseVertex, DrawIndex and
 * BaseInstance for direct, indexed, multi, indirect and indexed indirect draws.
 *   drawparams ICD SPV_DIR      (VKT_GPU=1 submits and checks all 512 pixels)
 */
#include "vkt.h"
#define W 64
#define H 8
static uint32_t expect[H][W][4];
static void put(int x, int y, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{ expect[y][x][0] = a; expect[y][x][1] = b; expect[y][x][2] = c; expect[y][x][3] = d; }

int main(int argc, char **argv)
{
   struct vkt t;
   const char *exts[] = { "VK_EXT_multi_draw" };
   VkPhysicalDeviceMultiDrawFeaturesEXT md = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTI_DRAW_FEATURES_EXT, .multiDraw = VK_TRUE };
   vkt_init(&t, argc, argv, &md, exts, 1);
   VkFormat fmt = VK_FORMAT_R32G32B32A32_UINT;
   VkPipelineLayout lay = vkt_empty_layout(&t);
   VkPipeline pdp = vkt_graphics(&t, "drawparams.vert", "passu4.frag", VK_PRIMITIVE_TOPOLOGY_POINT_LIST, fmt, lay);
   VkPipeline pplain = vkt_graphics(&t, "plain.vert", "passu4.frag", VK_PRIMITIVE_TOPOLOGY_POINT_LIST, fmt, lay);
   VkPipeline pid = vkt_graphics(&t, "drawid.vert", "passu4.frag", VK_PRIMITIVE_TOPOLOGY_POINT_LIST, fmt, lay);
   struct vkt_target tg = vkt_target(&t, W, H, fmt, 16);

   struct vkt_buf ib = vkt_buffer(&t, 256, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
   for (uint32_t i = 0; i < 64; i++) ((uint32_t *)ib.map)[i] = i;
   struct vkt_buf ind = vkt_buffer(&t, 8192, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
   uint32_t *w = ind.map;
   /* 0: three VkDrawIndirectCommand, stride 16 */
   for (int i = 0; i < 3; i++) { w[i * 4 + 0] = 1; w[i * 4 + 1] = 1; w[i * 4 + 2] = 20 + 2 * i; w[i * 4 + 3] = 3; }
   /* 256: two VkDrawIndexedIndirectCommand, stride 32 */
   uint32_t *x = w + 64;
   x[0] = 1; x[1] = 1; x[2] = 0; x[3] = 30; x[4] = 4;
   x[8] = 1; x[9] = 1; x[10] = 1; x[11] = 33; x[12] = 4;
   /* 512: three draws for the plain pipeline, stride 20 (multi-record packet) */
   uint32_t *y = w + 128;
   for (int i = 0; i < 3; i++) { y[i * 5 + 0] = 1; y[i * 5 + 1] = 1; y[i * 5 + 2] = 50 + 2 * i; y[i * 5 + 3] = 6; }
   /* 768: one draw for the drawid pipeline, stride 2048 (ignored for one record) */
   uint32_t *z = w + 192;
   z[0] = 1; z[1] = 1; z[2] = 60; z[3] = 7;
   /* 1024: four records with a stride over the 1020-byte packet limit (1040) */
   for (int i = 0; i < 4; i++) { uint32_t *r = w + 256 + i * 260; r[0] = 1; r[1] = 1; r[2] = 44 + i; r[3] = 7; }

   memset(expect, 0xff, sizeof(expect));
   put(3, 0, 3, 0, 0, 3);
   put(7, 1, 5, 0, 1, 7);
   for (int i = 0; i < 3; i++) put(10 + 2 * i, 2, 10 + 2 * i, i, 2, 10 + 2 * i);
   for (int i = 0; i < 3; i++) put(20 + 2 * i, 3, 20 + 2 * i, i, 3, 20 + 2 * i);
   put(30, 4, 30, 0, 4, 30);
   put(34, 4, 33, 1, 4, 34);
   put(40, 5, 40, 0, 5, 40);
   for (int i = 0; i < 3; i++) put(50 + 2 * i, 6, 50 + 2 * i, 6, 77, 0);
   put(60, 7, 500, 7, 60, 1);
   for (int i = 0; i < 4; i++) put(44 + i, 7, 500 + i, 7, 44 + i, 1);

   VkCommandBuffer cb = vkt_begin(&t);
   VkClearColorValue clear = { .uint32 = { ~0u, ~0u, ~0u, ~0u } };
   vkt_begin_render(&t, cb, &tg, &clear);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pdp);
   t.vkCmdBindIndexBuffer(cb, ib.b, 0, VK_INDEX_TYPE_UINT32);
   t.vkCmdDraw(cb, 1, 1, 3, 0);
   t.vkCmdDrawIndexed(cb, 1, 1, 2, 5, 1);
   VkMultiDrawInfoEXT mdi[3] = { { 10, 1 }, { 12, 1 }, { 14, 1 } };
   t.vkCmdDrawMultiEXT(cb, 3, mdi, 1, 2, sizeof(VkMultiDrawInfoEXT));
   t.vkCmdDrawIndirect(cb, ind.b, 0, 3, 16);
   t.vkCmdDrawIndexedIndirect(cb, ind.b, 256, 2, 32);
   t.vkCmdDraw(cb, 1, 1, 40, 5);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pplain);
   t.vkCmdDrawIndirect(cb, ind.b, 512, 3, 20);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pid);
   t.vkCmdDrawIndirect(cb, ind.b, 768, 1, 2048);
   t.vkCmdDrawIndirect(cb, ind.b, 1024, 4, 1040);
   vkt_end_render(&t, cb, &tg);
   int checks = 0;
   if (!t.gpu) {
      VKR(t.vkEndCommandBuffer(cb));
      printf("RECORDED drawparams (no GPU: pixels not checked)\n");
      return vkt_done(&t, "drawparams", 0);
   }
   vkt_submit(&t, cb);
   const uint32_t *px = tg.rb.map;
   for (int yy = 0; yy < H; yy++)
      for (int xx = 0; xx < W; xx++) {
         const uint32_t *p = px + (yy * W + xx) * 4;
         checks++;
         VKT_CHECK(!memcmp(p, expect[yy][xx], 16), "pixel %d,%d = %u %u %u %u expected %u %u %u %u", xx, yy,
                   p[0], p[1], p[2], p[3], expect[yy][xx][0], expect[yy][xx][1], expect[yy][xx][2], expect[yy][xx][3]);
      }
   return vkt_done(&t, "drawparams", checks);
}

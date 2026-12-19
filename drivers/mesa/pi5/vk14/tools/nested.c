/* VK_EXT_nested_command_buffer: secondaries executing secondaries.
 * Inside dynamic rendering: S1 executes S2, which executes S3 (depth 3).
 * Each fills its own quadrant of a 16x16 R32_UINT target (scissor), S3
 * with 3000 draws so its BCL spans several BOs. S1 draws after its
 * nested execute (state re-emitted). Quadrant 0 keeps the clear value.
 * Outside rendering: S5 executes S4, which fills a buffer.
 *   nested ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#define W 16

static VkCommandBuffer secondary(struct vkt *t, int in_pass, const VkFormat *fmt)
{
   VkCommandBufferAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = t->pool,
                                      .level = VK_COMMAND_BUFFER_LEVEL_SECONDARY, .commandBufferCount = 1 };
   VkCommandBuffer cb; VKR(t->vkAllocateCommandBuffers(t->dev, &ai, &cb));
   VkCommandBufferInheritanceRenderingInfo ri = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO,
      .colorAttachmentCount = 1, .pColorAttachmentFormats = fmt, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
   VkCommandBufferInheritanceInfo ii = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO, .pNext = in_pass ? &ri : NULL };
   VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .pInheritanceInfo = &ii,
      .flags = in_pass ? VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT : 0 };
   VKR(t->vkBeginCommandBuffer(cb, &bi));
   return cb;
}

static void quad_draw(struct vkt *t, VkCommandBuffer cb, VkPipeline p, VkPipelineLayout l, int q, uint32_t c, int n)
{
   VkViewport vp = { 0, 0, W, W, 0, 1 };
   VkRect2D sc = { { (q & 1) * W / 2, (q >> 1) * W / 2 }, { W / 2, W / 2 } };
   t->vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
   t->vkCmdSetViewport(cb, 0, 1, &vp);
   t->vkCmdSetScissor(cb, 0, 1, &sc);
   t->vkCmdPushConstants(cb, l, VK_SHADER_STAGE_VERTEX_BIT, 0, 4, &c);
   for (int i = 0; i < n; i++)
      t->vkCmdDraw(cb, 3, 1, 0, 0);
}

int main(int argc, char **argv)
{
   struct vkt t;
   const char *exts[] = { "VK_EXT_nested_command_buffer" };
   VkPhysicalDeviceNestedCommandBufferFeaturesEXT nf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_NESTED_COMMAND_BUFFER_FEATURES_EXT,
      .nestedCommandBuffer = VK_TRUE, .nestedCommandBufferRendering = VK_TRUE, .nestedCommandBufferSimultaneousUse = VK_TRUE };
   vkt_init(&t, argc, argv, &nf, exts, 1);
   int checks = 0;

   VkPhysicalDeviceNestedCommandBufferFeaturesEXT qf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_NESTED_COMMAND_BUFFER_FEATURES_EXT };
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &qf };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &f2);
   VkPhysicalDeviceNestedCommandBufferPropertiesEXT np = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_NESTED_COMMAND_BUFFER_PROPERTIES_EXT };
   VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &np };
   t.vkGetPhysicalDeviceProperties2(t.pd, &p2);
   checks += 2;
   VKT_CHECK(qf.nestedCommandBuffer && qf.nestedCommandBufferRendering && qf.nestedCommandBufferSimultaneousUse,
             "features %u %u %u", qf.nestedCommandBuffer, qf.nestedCommandBufferRendering, qf.nestedCommandBufferSimultaneousUse);
   VKT_CHECK(np.maxCommandBufferNestingLevel >= 3, "maxCommandBufferNestingLevel %u", np.maxCommandBufferNestingLevel);

   const VkFormat fmt = VK_FORMAT_R32_UINT;
   struct vkt_target tg = vkt_target(&t, W, W, fmt, 4);
   VkPushConstantRange pcr = { VK_SHADER_STAGE_VERTEX_BIT, 0, 4 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkPipeline p = vkt_graphics(&t, "nest.vert", "passu4.frag", VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, fmt, pl);
   checks++;

   VkCommandBuffer s3 = secondary(&t, 1, &fmt);
   quad_draw(&t, s3, p, pl, 3, 0x33, 3000);
   VKR(t.vkEndCommandBuffer(s3));
   VkCommandBuffer s2 = secondary(&t, 1, &fmt);
   quad_draw(&t, s2, p, pl, 2, 0x22, 1);
   t.vkCmdExecuteCommands(s2, 1, &s3);
   VKR(t.vkEndCommandBuffer(s2));
   VkCommandBuffer s1 = secondary(&t, 1, &fmt);
   t.vkCmdExecuteCommands(s1, 1, &s2);
   quad_draw(&t, s1, p, pl, 1, 0x11, 1);
   VKR(t.vkEndCommandBuffer(s1));

   struct vkt_buf fb = vkt_buffer(&t, 256, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   memset(fb.map, 0, 256);
   VkCommandBuffer s4 = secondary(&t, 0, &fmt);
   t.vkCmdFillBuffer(s4, fb.b, 0, 256, 0xabcd1234);
   VKR(t.vkEndCommandBuffer(s4));
   VkCommandBuffer s5 = secondary(&t, 0, &fmt);
   t.vkCmdExecuteCommands(s5, 1, &s4);
   VKR(t.vkEndCommandBuffer(s5));
   checks++;

   VkCommandBuffer cb = vkt_begin(&t);
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .image = tg.img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   VkRenderingAttachmentInfo ca = { .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = tg.view,
      .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .clearValue = { .color = { .uint32 = { 0x99 } } } };
   VkRenderingInfo ri = { .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .flags = VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT,
      .renderArea = { { 0, 0 }, { W, W } }, .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ca };
   t.vkCmdBeginRendering(cb, &ri);
   t.vkCmdExecuteCommands(cb, 1, &s1);
   vkt_end_render(&t, cb, &tg);
   t.vkCmdExecuteCommands(cb, 1, &s5);
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   vkt_submit(&t, cb);
   checks++;

   if (t.gpu) {
      const uint32_t *px = tg.rb.map, want[4] = { 0x99, 0x11, 0x22, 0x33 };
      for (int y = 0; y < W; y++)
         for (int x = 0; x < W; x++) {
            const int q = (x >= W / 2) + 2 * (y >= W / 2);
            if (px[y * W + x] != want[q]) {
               vkt_fail++;
               if (vkt_fail < 8) printf("FAIL pixel %d,%d = 0x%x expected 0x%x\n", x, y, px[y * W + x], want[q]);
            }
         }
      checks++;
      const uint32_t *f = fb.map;
      checks++;
      VKT_CHECK(f[0] == 0xabcd1234 && f[63] == 0xabcd1234, "fill %08x %08x", f[0], f[63]);
   } else {
      printf("RECORDED nested (no GPU: values not checked)\n");
   }
   return vkt_done(&t, "nested", checks);
}

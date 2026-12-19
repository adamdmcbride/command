/* VK_EXT_transform_feedback check:
 *  1. capture 4 points, End writes the counters;
 *  2. in the same render pass, Begin from the counters and capture 3 more;
 *  3. in a second render pass, vkCmdDrawIndirectByteCountEXT draws as many
 *     vertices as buffer 1 holds and captures them into a new buffer (and
 *     buffer 1 from offset 512).
 *   xfb ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#define W 32
#define H 32

static VkPipeline pipe(struct vkt *t, VkPipelineLayout l)
{
   VkFormat fmt = VK_FORMAT_R32G32B32A32_UINT;
   VkPipelineShaderStageCreateInfo st[2] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
        .module = vkt_shader(t, "xfb.vert"), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
        .module = vkt_shader(t, "xfb.frag"), .pName = "main" } };
   VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
   VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST };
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
      .stageCount = 2, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia,
      .pViewportState = &vps, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cbs,
      .pDynamicState = &dyn, .layout = l };
   VkPipeline p; VKR(t->vkCreateGraphicsPipelines(t->dev, VK_NULL_HANDLE, 1, &gci, NULL, &p));
   return p;
}

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceTransformFeedbackFeaturesEXT xf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT };
   const char *ext[] = { "VK_EXT_transform_feedback" };
   vkt_init(&t, argc, argv, &xf, ext, 1);
   int checks = 0;
   checks++;
   VKT_CHECK(xf.transformFeedback, "transformFeedback %d", xf.transformFeedback);
   VkPhysicalDeviceTransformFeedbackPropertiesEXT xp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_PROPERTIES_EXT };
   VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &xp };
   t.vkGetPhysicalDeviceProperties2(t.pd, &p2);
   checks++;
   VKT_CHECK(xp.maxTransformFeedbackBuffers >= 2 && xp.transformFeedbackDraw, "buffers %u draw %d",
             xp.maxTransformFeedbackBuffers, xp.transformFeedbackDraw);

   PFN_vkCmdBindTransformFeedbackBuffersEXT bind = (void *)t.gipa(t.inst, "vkCmdBindTransformFeedbackBuffersEXT");
   PFN_vkCmdBeginTransformFeedbackEXT begin = (void *)t.gipa(t.inst, "vkCmdBeginTransformFeedbackEXT");
   PFN_vkCmdEndTransformFeedbackEXT end = (void *)t.gipa(t.inst, "vkCmdEndTransformFeedbackEXT");
   PFN_vkCmdDrawIndirectByteCountEXT dbc = (void *)t.gipa(t.inst, "vkCmdDrawIndirectByteCountEXT");
   checks++;
   VKT_CHECK(bind && begin && end && dbc, "entrypoints %p %p %p %p", bind, begin, end, dbc);
   if (!bind || !begin || !end || !dbc)
      return vkt_done(&t, "xfb", checks);

   const VkBufferUsageFlags xu = VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT;
   const VkBufferUsageFlags cu = VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_COUNTER_BUFFER_BIT_EXT |
                                 VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
   struct vkt_buf b0 = vkt_buffer(&t, 1024, xu), b1 = vkt_buffer(&t, 1024, xu), b2 = vkt_buffer(&t, 1024, xu);
   struct vkt_buf cnt = vkt_buffer(&t, 64, cu);
   memset(b0.map, 0xee, 1024); memset(b1.map, 0xee, 1024); memset(b2.map, 0xee, 1024);
   memset(cnt.map, 0xcc, 64);

   VkPipelineLayout l = vkt_empty_layout(&t);
   VkPipeline p = pipe(&t, l);
   struct vkt_target tg = vkt_target(&t, W, H, VK_FORMAT_R32G32B32A32_UINT, 16);
   VkClearColorValue clear = { .uint32 = { 0, 0, 0, 0 } };

   VkCommandBuffer cb = vkt_begin(&t);
   vkt_begin_render(&t, cb, &tg, &clear);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
   VkBuffer bufs[2] = { b0.b, b1.b };
   VkDeviceSize offs[2] = { 0, 0 }, sizes[2] = { 1024, VK_WHOLE_SIZE };
   bind(cb, 0, 2, bufs, offs, sizes);
   VkBuffer cbufs[2] = { cnt.b, cnt.b };
   VkDeviceSize coffs[2] = { 0, 4 };
   begin(cb, 0, 0, NULL, NULL);
   t.vkCmdDraw(cb, 4, 1, 0, 0);
   end(cb, 0, 2, cbufs, coffs);
   begin(cb, 0, 2, cbufs, coffs);
   t.vkCmdDraw(cb, 3, 1, 10, 0);
   end(cb, 0, 2, cbufs, coffs);
   vkt_end_render(&t, cb, &tg);

   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFORM_FEEDBACK_COUNTER_WRITE_BIT_EXT,
      .dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_TRANSFORM_FEEDBACK_COUNTER_READ_BIT_EXT };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFORM_FEEDBACK_BIT_EXT,
                          VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_TRANSFORM_FEEDBACK_BIT_EXT,
                          0, 1, &mb, 0, NULL, 0, NULL);

   vkt_begin_render(&t, cb, &tg, &clear);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
   VkBuffer bufs2[2] = { b2.b, b1.b };
   VkDeviceSize offs2[2] = { 0, 512 };
   bind(cb, 0, 2, bufs2, offs2, NULL);
   VkDeviceSize coffs2[2] = { 8, 12 };
   begin(cb, 0, 0, NULL, NULL);
   dbc(cb, 1, 0, cnt.b, 4, 0, 16);
   end(cb, 0, 2, cbufs, coffs2);
   vkt_end_render(&t, cb, &tg);
   VkMemoryBarrier hb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFORM_FEEDBACK_WRITE_BIT_EXT | VK_ACCESS_TRANSFORM_FEEDBACK_COUNTER_WRITE_BIT_EXT,
      .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFORM_FEEDBACK_BIT_EXT, VK_PIPELINE_STAGE_HOST_BIT,
                          0, 1, &hb, 0, NULL, 0, NULL);
   vkt_submit(&t, cb);
   checks++;

   if (t.gpu) {
      const uint32_t *c = cnt.map;
      checks++;
      VKT_CHECK(c[0] == 7 * 32 && c[1] == 7 * 16, "counters %u %u expected 224 112", c[0], c[1]);
      checks++;
      /* counters are relative to the bound offset */
      VKT_CHECK(c[2] == 7 * 32 && c[3] == 7 * 16, "draw-by-count counters %u %u expected 224 112", c[2], c[3]);
      const int vid[7] = { 0, 1, 2, 3, 10, 11, 12 };
      for (int i = 0; i < 7; i++) {
         const float *r = (const float *)((const uint8_t *)b0.map + 32 * i);
         const float *q = (const float *)((const uint8_t *)b1.map + 16 * i);
         const float v = vid[i];
         checks++;
         VKT_CHECK(r[0] == v && r[1] == 2 * v && r[2] == 0 && r[3] == 7 && r[5] == v + 100,
                   "b0[%d] = %g %g %g %g . %g", i, r[0], r[1], r[2], r[3], r[5]);
         checks++;
         VKT_CHECK(q[0] == (v + 0.5f) / 16.0f - 1.0f && q[1] == -0.5f && q[2] == 0.25f && q[3] == 1.0f,
                   "b1[%d] = %g %g %g %g", i, q[0], q[1], q[2], q[3]);
         const float *s = (const float *)((const uint8_t *)b2.map + 32 * i);
         checks++;
         VKT_CHECK(s[0] == i && s[5] == i + 100, "b2[%d] = %g . %g", i, s[0], s[5]);
         const float *u = (const float *)((const uint8_t *)b1.map + 512 + 16 * i);
         checks++;
         VKT_CHECK(u[0] == (i + 0.5f) / 16.0f - 1.0f, "b1[512+%d] = %g", i, u[0]);
      }
      const uint32_t *e = (const uint32_t *)((const uint8_t *)b0.map + 7 * 32);
      checks++;
      VKT_CHECK(e[0] == 0xeeeeeeee, "b0 written past 7 records: %x", e[0]);
   }
   return vkt_done(&t, "xfb", checks);
}

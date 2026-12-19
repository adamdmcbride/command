/* VK_EXT_vertex_input_dynamic_state check: one pipeline with VERTEX_INPUT_EXT
 * dynamic; rows drawn with different formats (RGBA8 and BGRA8 unorm, which
 * the shader swaps through a uniform), strides, offsets, a missing float and
 * a missing integer input (0, 0, 0, 1), and an instance-rate binding with
 * divisor 2; with VK_EXT_legacy_vertex_attributes an unaligned offset and
 * stride, and a uint format read by a float input (the bits arrive).
 *   vidyn ICD SPV_DIR   (VKT_GPU=1 checks every pixel)
 */
#include "vkt.h"
#define W 32
#define H 8
static uint32_t expect[H][W][4];
static void put(int x, int y, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{ expect[y][x][0] = a; expect[y][x][1] = b; expect[y][x][2] = c; expect[y][x][3] = d; }

int main(int argc, char **argv)
{
   struct vkt t;
   const char *exts[] = { "VK_EXT_vertex_input_dynamic_state", "VK_EXT_legacy_vertex_attributes" };
   VkPhysicalDeviceLegacyVertexAttributesFeaturesEXT lf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LEGACY_VERTEX_ATTRIBUTES_FEATURES_EXT };
   VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT vf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT, .pNext = &lf };
   vkt_init(&t, argc, argv, &vf, exts, 2);
   VKT_CHECK(vf.vertexInputDynamicState && lf.legacyVertexAttributes, "features %d %d",
             vf.vertexInputDynamicState, lf.legacyVertexAttributes);
   PFN_vkCmdSetVertexInputEXT setvi =
      (PFN_vkCmdSetVertexInputEXT)t.gipa(t.inst, "vkCmdSetVertexInputEXT");
   VKT_CHECK(setvi != NULL, "no vkCmdSetVertexInputEXT");
   VkFormat fmt = VK_FORMAT_R32G32B32A32_UINT;
   VkPipelineLayout lay = vkt_empty_layout(&t);

   VkPipelineShaderStageCreateInfo st[2] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vkt_shader(&t, "vidyn.vert"), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = vkt_shader(&t, "passu4.frag"), .pName = "main" } };
   VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST };
   VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
   VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1 };
   VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1 };
   VkPipelineColorBlendAttachmentState cba = { .colorWriteMask = 0xf };
   VkPipelineColorBlendStateCreateInfo cbs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba };
   VkDynamicState ds[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_VERTEX_INPUT_EXT };
   VkPipelineDynamicStateCreateInfo dyn = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 3, .pDynamicStates = ds };
   VkPipelineRenderingCreateInfo rci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt };
   VkGraphicsPipelineCreateInfo gci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &rci, .stageCount = 2, .pStages = st,
      .pVertexInputState = NULL, .pInputAssemblyState = &ia, .pViewportState = &vps, .pRasterizationState = &rs, .pMultisampleState = &ms,
      .pColorBlendState = &cbs, .pDynamicState = &dyn, .layout = lay };
   VkPipeline pipe; VKR(t.vkCreateGraphicsPipelines(t.dev, VK_NULL_HANDLE, 1, &gci, NULL, &pipe));
   struct vkt_target tg = vkt_target(&t, W, H, fmt, 16);

   /* buffer 0: 16 RGBA8 texels at stride 4; buffer 1: 16 uvec4 at offset 4, stride 20 */
   struct vkt_buf vb0 = vkt_buffer(&t, 4096, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
   struct vkt_buf vb1 = vkt_buffer(&t, 4096, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
   uint8_t *b0 = vb0.map;
   for (int i = 0; i < 64; i++) b0[i] = (uint8_t)(i * 3 + 1);
   uint32_t *b1 = (uint32_t *)((uint8_t *)vb1.map + 4);
   for (int i = 0; i < 16; i++) for (int k = 0; k < 4; k++) b1[i * 5 + k] = 1000u * k + i;
   /* at 2050: 16 uvec4 at stride 18 (unaligned) */
   uint8_t *b2 = (uint8_t *)vb1.map + 2050;
   for (int i = 0; i < 16; i++) for (int k = 0; k < 4; k++) {
      uint32_t v = 70000u + 100u * i + k;
      memcpy(b2 + i * 18 + k * 4, &v, 4);
   }

   memset(expect, 0xff, sizeof(expect));
   for (int i = 0; i < 16; i++) {
      const uint8_t *c = b0 + i * 4;
      put(i, 0, c[0], c[1], c[2], c[3]);              /* RGBA8 */
      put(i, 1, c[2], c[1], c[0], c[3]);              /* BGRA8: R/B swapped */
      put(i, 2, i, 1000 + i, 2000 + i, 3000 + i);     /* uint, offset+stride */
      put(i, 3, 0, 0, 0, 0x3f800000u);                /* missing float: (0,0,0,1.0) */
      put(i, 4, 0, 0, 0, 1);                          /* missing uint: (0,0,0,1) */
      put(i, 6, 70000 + 100 * i, 70001 + 100 * i, 70002 + 100 * i, 70003 + 100 * i); /* unaligned */
      put(i, 7, i, 1000 + i, 2000 + i, 3000 + i);     /* uint format, float input: bits */
   }
   for (int i = 0; i < 8; i++) {
      const uint8_t *c = b0 + (i / 2) * 4;
      put(i, 5, c[0], c[1], c[2], c[3]);              /* instance rate, divisor 2 */
   }

   VkVertexInputBindingDescription2EXT bind0 = { .sType = VK_STRUCTURE_TYPE_VERTEX_INPUT_BINDING_DESCRIPTION_2_EXT,
      .binding = 0, .stride = 4, .inputRate = VK_VERTEX_INPUT_RATE_VERTEX, .divisor = 1 };
   VkVertexInputBindingDescription2EXT bind1 = { .sType = VK_STRUCTURE_TYPE_VERTEX_INPUT_BINDING_DESCRIPTION_2_EXT,
      .binding = 1, .stride = 20, .inputRate = VK_VERTEX_INPUT_RATE_VERTEX, .divisor = 1 };
   VkVertexInputBindingDescription2EXT bindi = { .sType = VK_STRUCTURE_TYPE_VERTEX_INPUT_BINDING_DESCRIPTION_2_EXT,
      .binding = 0, .stride = 4, .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE, .divisor = 2 };
   VkVertexInputAttributeDescription2EXT aRGBA = { .sType = VK_STRUCTURE_TYPE_VERTEX_INPUT_ATTRIBUTE_DESCRIPTION_2_EXT,
      .location = 0, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = 0 };
   VkVertexInputAttributeDescription2EXT aBGRA = aRGBA; aBGRA.format = VK_FORMAT_B8G8R8A8_UNORM;
   VkVertexInputAttributeDescription2EXT aU = { .sType = VK_STRUCTURE_TYPE_VERTEX_INPUT_ATTRIBUTE_DESCRIPTION_2_EXT,
      .location = 1, .binding = 1, .format = VK_FORMAT_R32G32B32A32_UINT, .offset = 4 };
   VkVertexInputAttributeDescription2EXT aF = { .sType = VK_STRUCTURE_TYPE_VERTEX_INPUT_ATTRIBUTE_DESCRIPTION_2_EXT,
      .location = 2, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = 0 };
   VkVertexInputBindingDescription2EXT binds[2] = { bind0, bind1 };

   VkCommandBuffer cb = vkt_begin(&t);
   VkClearColorValue clear = { .uint32 = { ~0u, ~0u, ~0u, ~0u } };
   vkt_begin_render(&t, cb, &tg, &clear);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   VkBuffer bufs[2] = { vb0.b, vb1.b }; VkDeviceSize offs[2] = { 0, 0 };
   t.vkCmdBindVertexBuffers(cb, 0, 2, bufs, offs);
   uint32_t pc[3];
#define DRAW(m, r, in, nv, ni) do { pc[0] = m; pc[1] = r; pc[2] = in; \
      t.vkCmdPushConstants(cb, lay, VK_SHADER_STAGE_ALL, 0, 12, pc); t.vkCmdDraw(cb, nv, ni, 0, 0); } while (0)
   { VkVertexInputAttributeDescription2EXT a[3] = { aRGBA, aU, aF }; setvi(cb, 2, binds, 3, a); }
   DRAW(0, 0, 0, 16, 1);
   { VkVertexInputAttributeDescription2EXT a[3] = { aBGRA, aU, aF }; setvi(cb, 2, binds, 3, a); }
   DRAW(0, 1, 0, 16, 1);
   DRAW(1, 2, 0, 16, 1);
   { VkVertexInputAttributeDescription2EXT a[2] = { aRGBA, aU }; setvi(cb, 2, binds, 2, a); }
   DRAW(2, 3, 0, 16, 1);
   { VkVertexInputAttributeDescription2EXT a[2] = { aRGBA, aF }; setvi(cb, 2, binds, 2, a); }
   DRAW(1, 4, 0, 16, 1);
   { VkVertexInputBindingDescription2EXT bi[2] = { bindi, bind1 };
     VkVertexInputAttributeDescription2EXT a[3] = { aRGBA, aU, aF }; setvi(cb, 2, bi, 3, a); }
   DRAW(0, 5, 1, 1, 8);
   { VkVertexInputBindingDescription2EXT bu = bind1; bu.stride = 18;
     VkVertexInputBindingDescription2EXT bi[2] = { bind0, bu };
     VkVertexInputAttributeDescription2EXT au = aU; au.offset = 2050;
     VkVertexInputAttributeDescription2EXT a[3] = { aRGBA, au, aF }; setvi(cb, 2, bi, 3, a); }
   DRAW(1, 6, 0, 16, 1);
   { VkVertexInputAttributeDescription2EXT am = aU; am.location = 0;
     VkVertexInputAttributeDescription2EXT a2 = aU;
     VkVertexInputAttributeDescription2EXT a[3] = { am, a2, aF }; setvi(cb, 2, binds, 3, a); }
   DRAW(3, 7, 0, 16, 1);
   vkt_end_render(&t, cb, &tg);
   int checks = 1;
   if (!t.gpu) {
      VKR(t.vkEndCommandBuffer(cb));
      printf("RECORDED vidyn (no GPU: pixels not checked)\n");
      return vkt_done(&t, "vidyn", 0);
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
   return vkt_done(&t, "vidyn", checks);
}

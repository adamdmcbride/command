/* Tessellation evaluation shader as the last pre-rasterization stage:
 *  1. transform feedback from the TES: 2 patches (level 1, one triangle
 *     each) capture 6 vertices into 2 buffers;
 *  2. the TES writes gl_Layer (patch N -> layer N & 1) into a 2-layer
 *     target, and gl_CullDistance culls patch 2 (passthrough GS);
 *  3. the TES writes gl_ViewportIndex with 2 viewports (left/right half);
 *  4. multiview (viewMask 0b11) with tessellation, the TES reads gl_ViewIndex;
 *  5. cull distance from the TES with no geometry shader.
 *   tesslast ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"
#include <math.h>
#define W 16
#define H 16
#define G 0xdeadbeefu

static VkPipeline pipe(struct vkt *t, VkPipelineLayout l, const char *tes, const char *fs,
                       uint32_t nvp, uint32_t view_mask)
{
   VkFormat fmt = VK_FORMAT_R32G32B32A32_UINT;
   VkPipelineShaderStageCreateInfo st[4] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
        .module = vkt_shader(t, "tl.vert"), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
        .module = vkt_shader(t, "tl.tesc"), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
        .module = vkt_shader(t, tes), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
        .module = vkt_shader(t, fs), .pName = "main" } };
   VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
   VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST };
   VkPipelineTessellationStateCreateInfo ts = { .sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO,
      .patchControlPoints = 3 };
   VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = nvp, .scissorCount = nvp };
   VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1 };
   VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1 };
   VkPipelineColorBlendAttachmentState cba = { .colorWriteMask = 0xf };
   VkPipelineColorBlendStateCreateInfo cbs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1, .pAttachments = &cba };
   VkDynamicState ds[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
   VkPipelineDynamicStateCreateInfo dyn = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
      .dynamicStateCount = 2, .pDynamicStates = ds };
   VkPipelineRenderingCreateInfo rci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .viewMask = view_mask,
      .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt };
   VkGraphicsPipelineCreateInfo gci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &rci,
      .stageCount = 4, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pTessellationState = &ts,
      .pViewportState = &vps, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cbs,
      .pDynamicState = &dyn, .layout = l };
   VkPipeline p; VKR(t->vkCreateGraphicsPipelines(t->dev, VK_NULL_HANDLE, 1, &gci, NULL, &p));
   return p;
}

/* 2-layer colour target cleared to G, with a readback of both layers */
struct layered { VkImage img; VkImageView view; struct vkt_buf rb; };
static struct layered layered(struct vkt *t)
{
   struct layered r;
   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
      .format = VK_FORMAT_R32G32B32A32_UINT, .extent = { W, H, 1 }, .mipLevels = 1, .arrayLayers = 2, .samples = 1,
      .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT };
   VKR(t->vkCreateImage(t->dev, &ici, NULL, &r.img));
   VkMemoryRequirements mr; t->vkGetImageMemoryRequirements(t->dev, r.img, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
                                .memoryTypeIndex = vkt_memtype(t, mr.memoryTypeBits, 0) };
   VkDeviceMemory mem; VKR(t->vkAllocateMemory(t->dev, &mai, NULL, &mem));
   VKR(t->vkBindImageMemory(t->dev, r.img, mem, 0));
   VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = r.img,
      .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY, .format = ici.format, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2 } };
   VKR(t->vkCreateImageView(t->dev, &vci, NULL, &r.view));
   r.rb = vkt_buffer(t, (VkDeviceSize)W * H * 16 * 2, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   return r;
}

static void layered_begin(struct vkt *t, VkCommandBuffer cb, struct layered *tg, uint32_t view_mask,
                          uint32_t nvp, const VkViewport *vp, const VkRect2D *sc)
{
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .image = tg->img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2 } };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   VkRenderingAttachmentInfo ca = { .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = tg->view,
      .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .clearValue = { .color = { .uint32 = { G, G, G, G } } } };
   VkRenderingInfo ri = { .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = { { 0, 0 }, { W, H } },
                          .layerCount = view_mask ? 1 : 2, .viewMask = view_mask,
                          .colorAttachmentCount = 1, .pColorAttachments = &ca };
   t->vkCmdBeginRendering(cb, &ri);
   t->vkCmdSetViewport(cb, 0, nvp, vp);
   t->vkCmdSetScissor(cb, 0, nvp, sc);
}

static void layered_end(struct vkt *t, VkCommandBuffer cb, struct layered *tg)
{
   t->vkCmdEndRendering(cb);
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT, .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, .image = tg->img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2 } };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   VkBufferImageCopy r = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 2 }, .imageExtent = { W, H, 1 } };
   t->vkCmdCopyImageToBuffer(cb, tg->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, tg->rb.b, 1, &r);
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
}

/* expected(layer, x, y) -> pixel; counts and reports the wrong pixels */
typedef void (*expect_fn)(uint32_t l, uint32_t x, uint32_t y, uint32_t e[4]);
static int check_layers(struct layered *tg, const char *what, expect_fn ex)
{
   const uint32_t *px = tg->rb.map;
   int checks = 0;
   for (uint32_t l = 0; l < 2; l++) {
      uint32_t bad = 0, first[4] = { 0 }, fx = 0, fy = 0, fe[4] = { 0 };
      for (uint32_t y = 0; y < H; y++)
         for (uint32_t x = 0; x < W; x++) {
            const uint32_t *q = &px[((l * H + y) * W + x) * 4];
            uint32_t e[4];
            ex(l, x, y, e);
            if (memcmp(q, e, 16) && !bad++) {
               memcpy(first, q, 16); memcpy(fe, e, 16); fx = x; fy = y;
            }
         }
      checks++;
      VKT_CHECK(!bad, "%s layer %u: %u pixels wrong, first %u,%u = %x %x %x %x expected %x %x %x %x", what, l, bad,
                fx, fy, first[0], first[1], first[2], first[3], fe[0], fe[1], fe[2], fe[3]);
   }
   return checks;
}

static void ex_layer(uint32_t l, uint32_t x, uint32_t y, uint32_t e[4])
{
   (void)x; (void)y;
   e[0] = 10 * l + 7; e[1] = 0; e[2] = 5; e[3] = 1;
}
static void ex_viewport(uint32_t l, uint32_t x, uint32_t y, uint32_t e[4])
{
   (void)y;
   if (l) { e[0] = e[1] = e[2] = e[3] = G; return; }
   e[0] = x < W / 2 ? 7 : 17; e[1] = 0; e[2] = 5; e[3] = 1;
}
static void ex_multiview(uint32_t l, uint32_t x, uint32_t y, uint32_t e[4])
{
   (void)x; (void)y;
   e[0] = 10 * l + 7; e[1] = l; e[2] = 5; e[3] = 1;
}
static void ex_cull(uint32_t l, uint32_t x, uint32_t y, uint32_t e[4])
{
   (void)x; (void)y;
   if (l) { e[0] = e[1] = e[2] = e[3] = G; return; }
   e[0] = 7; e[1] = 0; e[2] = 5; e[3] = 1;
}

/* one render pass over the 2-layer target */
static int layered_test(struct vkt *t, VkPipelineLayout l, const char *what, const char *tes, uint32_t npatch,
                        uint32_t nvp, uint32_t view_mask, expect_fn ex)
{
   VkPipeline p = pipe(t, l, tes, "mvgs.frag", nvp, view_mask);
   struct layered tg = layered(t);
   VkViewport vp[2] = { { 0, 0, W, H, 0, 1 }, { 0, 0, W, H, 0, 1 } };
   VkRect2D sc[2] = { { { 0, 0 }, { W, H } }, { { 0, 0 }, { W, H } } };
   if (nvp == 2) {
      vp[0].width = vp[1].width = W / 2;
      vp[1].x = W / 2;
      sc[0].extent.width = sc[1].extent.width = W / 2;
      sc[1].offset.x = W / 2;
   }
   VkCommandBuffer cb = vkt_begin(t);
   layered_begin(t, cb, &tg, view_mask, nvp, vp, sc);
   t->vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
   t->vkCmdDraw(cb, 3 * npatch, 1, 0, 0);
   layered_end(t, cb, &tg);
   vkt_submit(t, cb);
   int checks = 1;
   if (t->gpu)
      checks += check_layers(&tg, what, ex);
   return checks;
}

static int xfb_test(struct vkt *t, VkPipelineLayout l)
{
   PFN_vkCmdBindTransformFeedbackBuffersEXT bind = (void *)t->gipa(t->inst, "vkCmdBindTransformFeedbackBuffersEXT");
   PFN_vkCmdBeginTransformFeedbackEXT begin = (void *)t->gipa(t->inst, "vkCmdBeginTransformFeedbackEXT");
   PFN_vkCmdEndTransformFeedbackEXT end = (void *)t->gipa(t->inst, "vkCmdEndTransformFeedbackEXT");
   int checks = 1;
   VKT_CHECK(bind && begin && end, "xfb entrypoints %p %p %p", bind, begin, end);
   if (!bind || !begin || !end)
      return checks;

   const VkBufferUsageFlags xu = VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT;
   struct vkt_buf b0 = vkt_buffer(t, 512, xu), b1 = vkt_buffer(t, 512, xu);
   struct vkt_buf cnt = vkt_buffer(t, 64, VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_COUNTER_BUFFER_BIT_EXT);
   memset(b0.map, 0xee, 512); memset(b1.map, 0xee, 512); memset(cnt.map, 0xcc, 64);

   VkPipeline p = pipe(t, l, "tlx.tese", "tlc.frag", 1, 0);
   checks++;
   struct vkt_target tg = vkt_target(t, W, H, VK_FORMAT_R32G32B32A32_UINT, 16);
   VkClearColorValue clear = { .uint32 = { 0, 0, 0, 0 } };
   VkCommandBuffer cb = vkt_begin(t);
   vkt_begin_render(t, cb, &tg, &clear);
   t->vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
   VkBuffer bufs[2] = { b0.b, b1.b };
   VkDeviceSize offs[2] = { 0, 0 };
   bind(cb, 0, 2, bufs, offs, NULL);
   VkBuffer cbufs[2] = { cnt.b, cnt.b };
   VkDeviceSize coffs[2] = { 0, 4 };
   begin(cb, 0, 0, NULL, NULL);
   t->vkCmdDraw(cb, 6, 1, 0, 0);
   end(cb, 0, 2, cbufs, coffs);
   vkt_end_render(t, cb, &tg);
   VkMemoryBarrier hb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFORM_FEEDBACK_WRITE_BIT_EXT | VK_ACCESS_TRANSFORM_FEEDBACK_COUNTER_WRITE_BIT_EXT,
      .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFORM_FEEDBACK_BIT_EXT, VK_PIPELINE_STAGE_HOST_BIT,
                           0, 1, &hb, 0, NULL, 0, NULL);
   vkt_submit(t, cb);
   checks++;
   if (!t->gpu)
      return checks;

   const uint32_t *c = cnt.map;
   checks++;
   VKT_CHECK(c[0] == 6 * 32 && c[1] == 6 * 16, "xfb counters %u %u expected 192 96", c[0], c[1]);
   /* each patch is one triangle whose corners are the control points; the
    * corner order within the triangle is the tessellator's */
   static const float corner[3][2] = { { -1, -1 }, { 3, -1 }, { -1, 3 } };
   for (int patch = 0; patch < 2; patch++) {
      unsigned seen = 0;
      for (int k = 0; k < 3; k++) {
         const int i = 3 * patch + k;
         const float *r = (const float *)((const uint8_t *)b0.map + 32 * i);
         const float *q = (const float *)((const uint8_t *)b1.map + 16 * i);
         const int w = (int)lrintf(r[0]);
         const int ok = w >= 1 && w <= 3 && fabsf(r[0] - w) < 1e-4f && r[1] == patch && r[2] == 7.0f &&
                        fabsf(r[3] - 1.0f) < 1e-4f && fabsf(r[5] - (w + 100.0f)) < 1e-3f;
         checks++;
         VKT_CHECK(ok, "xfb b0[%d] = %g %g %g %g . %g", i, r[0], r[1], r[2], r[3], r[5]);
         if (!ok)
            continue;
         seen |= 1u << (w - 1);
         checks++;
         VKT_CHECK(fabsf(q[0] - corner[w - 1][0]) < 1e-4f && fabsf(q[1] - corner[w - 1][1]) < 1e-4f &&
                   q[2] == 0.5f && q[3] == 1.0f, "xfb b1[%d] = %g %g %g %g (corner %d)", i, q[0], q[1], q[2], q[3], w);
      }
      checks++;
      VKT_CHECK(seen == 7, "xfb patch %d corners seen %x", patch, seen);
   }
   const uint32_t *e = (const uint32_t *)((const uint8_t *)b0.map + 6 * 32);
   checks++;
   VKT_CHECK(e[0] == 0xeeeeeeee, "xfb b0 written past 6 records: %x", e[0]);
   return checks;
}

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceTransformFeedbackFeaturesEXT xf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT };
   const char *ext[] = { "VK_EXT_transform_feedback" };
   vkt_init(&t, argc, argv, &xf, ext, 1);
   int checks = 0;
   VkPhysicalDeviceVulkan12Features f12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
   VkPhysicalDeviceVulkan11Features f11 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, .pNext = &f12 };
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f11 };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &f2);
   checks++;
   VKT_CHECK(f2.features.tessellationShader && f2.features.multiViewport && f2.features.shaderCullDistance &&
             xf.transformFeedback, "tessellationShader %d multiViewport %d shaderCullDistance %d transformFeedback %d",
             f2.features.tessellationShader, f2.features.multiViewport, f2.features.shaderCullDistance,
             xf.transformFeedback);
   checks++;
   VKT_CHECK(f11.multiview && f11.multiviewTessellationShader, "multiview %d multiviewTessellationShader %d",
             f11.multiview, f11.multiviewTessellationShader);
   checks++;
   VKT_CHECK(f12.shaderOutputLayer && f12.shaderOutputViewportIndex, "shaderOutputLayer %d shaderOutputViewportIndex %d",
             f12.shaderOutputLayer, f12.shaderOutputViewportIndex);
   if (!f2.features.tessellationShader)
      return vkt_done(&t, "tesslast", checks);

   VkPipelineLayout l = vkt_empty_layout(&t);
   checks += xfb_test(&t, l);
   /* patches 0, 1, 2 -> layers 0, 1, 0; patch 2 is culled */
   checks += layered_test(&t, l, "layer", "tll.tese", 3, 1, 0, ex_layer);
   checks += layered_test(&t, l, "viewport", "tlv.tese", 2, 2, 0, ex_viewport);
   if (f11.multiviewTessellationShader)
      checks += layered_test(&t, l, "multiview", "tlm.tese", 1, 1, 0x3, ex_multiview);
   checks += layered_test(&t, l, "cull", "tlc.tese", 2, 1, 0, ex_cull);
   return vkt_done(&t, "tesslast", checks);
}

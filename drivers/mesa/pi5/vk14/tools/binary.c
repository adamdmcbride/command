/* VK_KHR_pipeline_binary: key -> binary -> data -> binary -> pipeline, for a
 * compute and a graphics pipeline; the rebuilt pipelines must give the same
 * results as compiled ones. Also the internal-cache path, the global key,
 * VK_INCOMPLETE / NOT_ENOUGH_SPACE and corrupt data.
 *   binary ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include "vkt.h"

static VkPipelineBinaryKHR from_pipeline(struct vkt *t, VkPipeline p)
{
   VkPipelineBinaryCreateInfoKHR ci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_CREATE_INFO_KHR, .pipeline = p };
   VkPipelineBinaryHandlesInfoKHR h = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_HANDLES_INFO_KHR };
   VKR(t->vkCreatePipelineBinariesKHR(t->dev, &ci, NULL, &h));
   VKT_CHECK(h.pipelineBinaryCount == 1, "binary count %u", h.pipelineBinaryCount);
   VkPipelineBinaryKHR b = VK_NULL_HANDLE;
   h.pipelineBinaryCount = 1; h.pPipelineBinaries = &b;
   VKR(t->vkCreatePipelineBinariesKHR(t->dev, &ci, NULL, &h));
   return b;
}

/* Gets the data, destroys the binary, and makes a new binary from the data. */
static VkPipelineBinaryKHR round_trip(struct vkt *t, VkPipelineBinaryKHR b, const VkPipelineBinaryKeyKHR *want, int *checks)
{
   VkPipelineBinaryDataInfoKHR di = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_DATA_INFO_KHR, .pipelineBinary = b };
   VkPipelineBinaryKeyKHR key = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR };
   size_t size = 0;
   VKR(t->vkGetPipelineBinaryDataKHR(t->dev, &di, &key, &size, NULL));
   (*checks)++;
   VKT_CHECK(key.keySize == want->keySize && !memcmp(key.key, want->key, key.keySize), "binary key != pipeline key");
   char *data = malloc(size);
   size_t small = size - 1;
   (*checks)++;
   VKT_CHECK(t->vkGetPipelineBinaryDataKHR(t->dev, &di, &key, &small, data) == VK_ERROR_NOT_ENOUGH_SPACE_KHR && small == size,
             "short buffer");
   VKR(t->vkGetPipelineBinaryDataKHR(t->dev, &di, &key, &size, data));
   t->vkReleaseCapturedPipelineDataKHR(t->dev, &(VkReleaseCapturedPipelineDataInfoKHR){
      .sType = VK_STRUCTURE_TYPE_RELEASE_CAPTURED_PIPELINE_DATA_INFO_KHR }, NULL);
   t->vkDestroyPipelineBinaryKHR(t->dev, b, NULL);

   VkPipelineBinaryDataKHR d = { size / 2, data };
   VkPipelineBinaryKeysAndDataKHR kd = { 1, &key, &d };
   VkPipelineBinaryCreateInfoKHR ci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_CREATE_INFO_KHR, .pKeysAndDataInfo = &kd };
   VkPipelineBinaryKHR nb = VK_NULL_HANDLE;
   VkPipelineBinaryHandlesInfoKHR h = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_HANDLES_INFO_KHR, .pipelineBinaryCount = 1,
                                        .pPipelineBinaries = &nb };
   (*checks)++;
   VKT_CHECK(t->vkCreatePipelineBinariesKHR(t->dev, &ci, NULL, &h) != VK_SUCCESS, "truncated data accepted");
   d.dataSize = size;
   h.pipelineBinaryCount = 1;
   VKR(t->vkCreatePipelineBinariesKHR(t->dev, &ci, NULL, &h));
   free(data);
   return nb;
}

static void from_cache(struct vkt *t, const void *create_info, const VkPipelineBinaryKeyKHR *want, int *checks)
{
   VkPipelineCreateInfoKHR pci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_INFO_KHR, .pNext = (void *)create_info };
   VkPipelineBinaryCreateInfoKHR ci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_CREATE_INFO_KHR, .pPipelineCreateInfo = &pci };
   VkPipelineBinaryKHR b = VK_NULL_HANDLE;
   VkPipelineBinaryHandlesInfoKHR h = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_HANDLES_INFO_KHR, .pipelineBinaryCount = 1,
                                        .pPipelineBinaries = &b };
   VkResult r = t->vkCreatePipelineBinariesKHR(t->dev, &ci, NULL, &h);
   (*checks)++;
   VKT_CHECK(r == VK_SUCCESS && b, "from internal cache: %d", r);
   if (r != VK_SUCCESS) return;
   VkPipelineBinaryDataInfoKHR di = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_DATA_INFO_KHR, .pipelineBinary = b };
   VkPipelineBinaryKeyKHR key = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR };
   size_t size = 0;
   VKR(t->vkGetPipelineBinaryDataKHR(t->dev, &di, &key, &size, NULL));
   (*checks)++;
   VKT_CHECK(!memcmp(key.key, want->key, 32), "cache binary key differs");
   t->vkDestroyPipelineBinaryKHR(t->dev, b, NULL);
}

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDevicePipelineBinaryFeaturesKHR bf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_BINARY_FEATURES_KHR };
   const char *ext[] = { "VK_KHR_pipeline_binary" };
   vkt_init(&t, argc, argv, &bf, ext, 1);
   int checks = 1;
   VKT_CHECK(bf.pipelineBinaries, "pipelineBinaries feature");

   VkPhysicalDevicePipelineBinaryPropertiesKHR bp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_BINARY_PROPERTIES_KHR };
   VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &bp };
   t.vkGetPhysicalDeviceProperties2(t.pd, &p2);
   printf("props internalCache %d control %d prefers %d precompiled %d compressed %d\n", bp.pipelineBinaryInternalCache,
          bp.pipelineBinaryInternalCacheControl, bp.pipelineBinaryPrefersInternalCache,
          bp.pipelineBinaryPrecompiledInternalCache, bp.pipelineBinaryCompressedData);

   VkPipelineBinaryKeyKHR g1 = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR }, g2 = g1;
   VKR(t.vkGetPipelineKeyKHR(t.dev, NULL, &g1));
   VKR(t.vkGetPipelineKeyKHR(t.dev, NULL, &g2));
   checks++;
   VKT_CHECK(g1.keySize == 32 && !memcmp(g1.key, g2.key, 32), "global key");

   /* --- compute --- */
   struct vkt_buf cbuf = vkt_buffer(&t, 64 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_compute c = vkt_compute(&t, "bin.comp", &cbuf, 1);
   VkPipelineCreateFlags2CreateInfoKHR cap = { .sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR,
                                               .flags = VK_PIPELINE_CREATE_2_CAPTURE_DATA_BIT_KHR };
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .pNext = &cap, .layout = c.l,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                 .module = vkt_shader(&t, "bin.comp"), .pName = "main" } };
   VkPipelineCreateInfoKHR kci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_INFO_KHR, .pNext = &cci };
   VkPipelineBinaryKeyKHR ck = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR }, ck2 = ck;
   VKR(t.vkGetPipelineKeyKHR(t.dev, &kci, &ck));
   VKR(t.vkGetPipelineKeyKHR(t.dev, &kci, &ck2));
   checks++;
   VKT_CHECK(ck.keySize == 32 && !memcmp(ck.key, ck2.key, 32) && memcmp(ck.key, g1.key, 32), "compute key");
   VkPipeline cp; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp));
   from_cache(&t, &cci, &ck, &checks);
   VkPipelineBinaryKHR cb = round_trip(&t, from_pipeline(&t, cp), &ck, &checks);
   t.vkDestroyPipeline(t.dev, cp, NULL);

   VkPipelineBinaryInfoKHR bi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_INFO_KHR, .binaryCount = 1, .pPipelineBinaries = &cb };
   VkComputePipelineCreateInfo bci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .pNext = &bi, .layout = c.l,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT } };
   VkPipelineCreationFeedback fb = { 0 };
   VkPipelineCreationFeedbackCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO,
                                                .pPipelineCreationFeedback = &fb };
   bi.pNext = &fci;
   VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &bci, NULL, &c.p));
   checks++;
   VKT_CHECK(fb.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT, "feedback");
   t.vkDestroyPipelineBinaryKHR(t.dev, cb, NULL); /* the pipeline keeps working */
   uint32_t k = 1000;
   vkt_dispatch(&t, &c, 4, &k, 4);
   if (t.gpu) {
      const uint32_t *v = cbuf.map;
      for (uint32_t i = 0; i < 64; i++) {
         checks++;
         VKT_CHECK(v[i] == i * 7 + 1000, "compute %u: %u", i, v[i]);
      }
   }

   /* --- graphics: 32 points x 4 instances into a 64x8 RGBA32UI target --- */
   const VkFormat fmt = VK_FORMAT_R32G32B32A32_UINT;
   struct vkt_target tg = vkt_target(&t, 64, 8, fmt, 16);
   VkPipelineLayout gl = vkt_empty_layout(&t);
   VkPipelineShaderStageCreateInfo st[2] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vkt_shader(&t, "plain.vert"), .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = vkt_shader(&t, "passu4.frag"), .pName = "main" } };
   VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
   VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST };
   VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
   VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1 };
   VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1 };
   VkPipelineColorBlendAttachmentState cba = { .colorWriteMask = 0xf };
   VkPipelineColorBlendStateCreateInfo cbs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba };
   VkDynamicState ds[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
   VkPipelineDynamicStateCreateInfo dyn = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = ds };
   VkPipelineRenderingCreateInfo rci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .pNext = &cap,
                                         .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt };
   VkGraphicsPipelineCreateInfo gci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &rci, .stageCount = 2, .pStages = st,
      .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vps, .pRasterizationState = &rs, .pMultisampleState = &ms,
      .pColorBlendState = &cbs, .pDynamicState = &dyn, .layout = gl };
   kci.pNext = &gci;
   VkPipelineBinaryKeyKHR gk = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR };
   VKR(t.vkGetPipelineKeyKHR(t.dev, &kci, &gk));
   checks++;
   VKT_CHECK(gk.keySize == 32 && memcmp(gk.key, ck.key, 32), "graphics key");
   VkPipeline gp; VKR(t.vkCreateGraphicsPipelines(t.dev, VK_NULL_HANDLE, 1, &gci, NULL, &gp));
   from_cache(&t, &gci, &gk, &checks);
   VkPipelineBinaryKHR gb = round_trip(&t, from_pipeline(&t, gp), &gk, &checks);
   t.vkDestroyPipeline(t.dev, gp, NULL);

   VkPipelineBinaryInfoKHR gbi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_INFO_KHR, .binaryCount = 1, .pPipelineBinaries = &gb };
   rci.pNext = &gbi;
   st[0].module = st[1].module = VK_NULL_HANDLE; /* ignored with binaries */
   VKR(t.vkCreateGraphicsPipelines(t.dev, VK_NULL_HANDLE, 1, &gci, NULL, &gp));
   t.vkDestroyPipelineBinaryKHR(t.dev, gb, NULL);

   VkCommandBuffer cmd = vkt_begin(&t);
   VkClearColorValue clear = { .uint32 = { 9, 9, 9, 9 } };
   vkt_begin_render(&t, cmd, &tg, &clear);
   t.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gp);
   t.vkCmdDraw(cmd, 32, 4, 0, 0);
   vkt_end_render(&t, cmd, &tg);
   vkt_submit(&t, cmd);
   if (t.gpu) {
      const uint32_t *px = tg.rb.map;
      for (uint32_t y = 0; y < 8; y++)
         for (uint32_t x = 0; x < 64; x++) {
            const uint32_t *p = &px[(y * 64 + x) * 4];
            uint32_t e[4] = { 9, 9, 9, 9 };
            if (x < 32 && y < 4) { e[0] = x; e[1] = y; e[2] = 77; e[3] = 0; }
            checks++;
            VKT_CHECK(!memcmp(p, e, 16), "pixel %u,%u: %u %u %u %u", x, y, p[0], p[1], p[2], p[3]);
         }
   }
   return vkt_done(&t, "binary", checks);
}

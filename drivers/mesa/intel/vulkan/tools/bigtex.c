/* Sampled images past the binding table (Command HasVK on Haswell: hardware for the first
 * table entries, the shader-side sampler beyond). NT = 642 sampled images (variable count,
 * update-after-bind, partially bound) and NC = 324 combined image samplers over 6 views of
 * 16x16x5-mip images in 6 formats (rgba8, srgb8, rgba16f, rgb10a2, rg16, r8) and 4 address modes.
 *  - compute: texelFetch (mip 0, 1), textureLod (LOD 0, 1.4), textureSize, textureQueryLevels,
 *    textureGather, textureGrad, textureLodOffset, combined textureLod with wrap, gatherOffset;
 *    every result at index k is checked against the hardware path (reference layout, k % 6 / 12)
 *  - fragment: implicit-LOD texture() at hardware index v vs far index 600 + v
 *  - cost per sample: 256 textureLod per invocation, hardware index 0 vs far index 600.
 *   bigtex ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#include <math.h>
#define NV 6
#define NT 642
#define NC 324
#define NO 12
#define W 16
#define MIPS 5
static const VkFormat fmts[NV] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R16G16B16A16_SFLOAT,
   VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_R16G16_UNORM, VK_FORMAT_R8_UNORM };
static const uint32_t cpp[NV] = { 4, 4, 8, 4, 4, 1 };
static uint32_t rng = 12345;
static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng >> 8; }
static uint16_t f2h(float f)
{
   uint32_t u; memcpy(&u, &f, 4);
   if ((u & 0x7fffffff) < 0x38800000) return 0;
   int e = (int)((u >> 23) & 0xff) - 127 + 15;
   return (uint16_t)(((u >> 16) & 0x8000) | ((uint32_t)e << 10) | ((u >> 13) & 0x3ff));
}
struct layout_set { VkDescriptorSetLayout l; VkPipelineLayout pl; VkDescriptorSet s; };
static struct layout_set mkset(struct vkt *t, uint32_t nt, uint32_t nc, VkSampler s, VkSampler *s4, VkImageView *views,
                               struct vkt_buf *out)
{
   struct layout_set r;
   const VkDescriptorBindingFlags uab = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
   VkDescriptorBindingFlags bf[4] = { 0, 0, uab, uab | VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT };
   VkDescriptorSetLayoutBindingFlagsCreateInfo bfi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, .bindingCount = 4, .pBindingFlags = bf };
   VkDescriptorSetLayoutBinding bd[4] = {
      { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL, NULL },
      { 1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_ALL, NULL },
      { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, nc, VK_SHADER_STAGE_ALL, NULL },
      { 3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, nt, VK_SHADER_STAGE_ALL, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &bfi,
      .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, .bindingCount = 4, .pBindings = bd };
   VKR(t->vkCreateDescriptorSetLayout(t->dev, &lci, NULL, &r.l));
   VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_ALL, .size = 32 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &r.l,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VKR(t->vkCreatePipelineLayout(t->dev, &plci, NULL, &r.pl));
   VkDescriptorPoolSize ps[4] = { { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 }, { VK_DESCRIPTOR_TYPE_SAMPLER, 1 },
      { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, nc }, { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, nt } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
      .maxSets = 1, .poolSizeCount = 4, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t->vkCreateDescriptorPool(t->dev, &dpci, NULL, &dp));
   VkDescriptorSetVariableDescriptorCountAllocateInfo vai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO,
      .descriptorSetCount = 1, .pDescriptorCounts = &nt };
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .pNext = &vai, .descriptorPool = dp,
      .descriptorSetCount = 1, .pSetLayouts = &r.l };
   VKR(t->vkAllocateDescriptorSets(t->dev, &dsai, &r.s));
   VkDescriptorImageInfo *ti = calloc(nt, sizeof(*ti)), *ci = calloc(nc, sizeof(*ci));
   for (uint32_t k = 0; k < nt; k++) ti[k] = (VkDescriptorImageInfo){ VK_NULL_HANDLE, views[k % NV], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
   for (uint32_t k = 0; k < nc; k++) ci[k] = (VkDescriptorImageInfo){ s4[k % 4], views[k % NV], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
   VkDescriptorImageInfo si = { s, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED };
   VkDescriptorBufferInfo bi = { out->b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w[4] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = r.s, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = r.s, .dstBinding = 1, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER, .pImageInfo = &si },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = r.s, .dstBinding = 2, .descriptorCount = nc, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = ci },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = r.s, .dstBinding = 3, .descriptorCount = nt, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = ti } };
   t->vkUpdateDescriptorSets(t->dev, 4, w, 0, NULL);
   free(ti); free(ci);
   return r;
}
static VkPipeline mkcomp(struct vkt *t, const char *spv, VkPipelineLayout pl)
{
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(t, spv), .pName = "main" } };
   VkPipeline p; VKR(t->vkCreateComputePipelines(t->dev, VK_NULL_HANDLE, 1, &cci, NULL, &p));
   return p;
}
static const char *what[NO] = { "texelFetch mip0", "texelFetch mip1", "textureLod 0", "textureLod 1.4", "textureSize",
   "textureQueryLevels", "textureGather", "textureGrad", "textureLodOffset", "combined textureLod wrap",
   "combined texelFetch", "textureGatherOffset" };
int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   VkPhysicalDeviceVulkan12Properties p12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES };
   VkPhysicalDeviceProperties2 pp2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p12 };
   t.vkGetPhysicalDeviceProperties2(t.pd, &pp2);
   printf("UAB sampled images per stage %u per set %u; samplers %u\n", p12.maxPerStageDescriptorUpdateAfterBindSampledImages,
          p12.maxDescriptorSetUpdateAfterBindSampledImages, p12.maxPerStageDescriptorUpdateAfterBindSamplers);
   checks++;
   VKT_CHECK(p12.maxPerStageDescriptorUpdateAfterBindSampledImages >= NT + NC &&
             p12.maxDescriptorSetUpdateAfterBindSampledImages >= NT + NC, "UAB sampled image limits too low for %u", NT + NC);
   /* images + views */
   VkImage img[NV]; VkImageView views[NV];
   struct vkt_buf up = vkt_buffer(&t, NV * 4096, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   VkCommandBuffer cb = vkt_begin(&t);
   for (int v = 0; v < NV; v++) {
      VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmts[v],
         .extent = { W, W, 1 }, .mipLevels = MIPS, .arrayLayers = 1, .samples = 1, .tiling = VK_IMAGE_TILING_OPTIMAL,
         .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
      VKR(t.vkCreateImage(t.dev, &ici, NULL, &img[v]));
      VkMemoryRequirements mr; t.vkGetImageMemoryRequirements(t.dev, img[v], &mr);
      VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = vkt_memtype(&t, mr.memoryTypeBits, 0) };
      VkDeviceMemory im; VKR(t.vkAllocateMemory(t.dev, &mai, NULL, &im)); VKR(t.vkBindImageMemory(t.dev, img[v], im, 0));
      VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
         .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .image = img[v],
         .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .subresourceRange = { 1, 0, MIPS, 0, 1 } };
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
      uint32_t off = v * 4096;
      for (uint32_t m = 0; m < MIPS; m++) {
         uint32_t w = W >> m, n = w * w * cpp[v];
         uint8_t *p = (uint8_t *)up.map + off;
         if (fmts[v] == VK_FORMAT_R16G16B16A16_SFLOAT)
            for (uint32_t i = 0; i < n / 2; i++) ((uint16_t *)p)[i] = f2h((float)(rnd() % 1000) / 999.0f);
         else
            for (uint32_t i = 0; i < n; i++) p[i] = (uint8_t)rnd();
         VkBufferImageCopy r = { .bufferOffset = off, .imageSubresource = { 1, m, 0, 1 }, .imageExtent = { w, w, 1 } };
         t.vkCmdCopyBufferToImage(cb, up.b, img[v], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
         off += (n + 15) & ~15u;
      }
      ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
      ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; ib.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
      VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img[v], .viewType = VK_IMAGE_VIEW_TYPE_2D,
         .format = fmts[v], .subresourceRange = { 1, 0, MIPS, 0, 1 } };
      VKR(t.vkCreateImageView(t.dev, &vci, NULL, &views[v]));
   }
   vkt_submit(&t, cb);
   VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
      .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR, .maxLod = 16 };
   VkSampler s; VKR(t.vkCreateSampler(t.dev, &sci, NULL, &s));
   static const VkSamplerAddressMode modes[4] = { VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT,
      VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER };
   VkSampler s4[4];
   for (int k = 0; k < 4; k++) {
      VkSamplerCreateInfo c = sci;
      c.addressModeU = c.addressModeV = modes[k]; c.addressModeW = modes[k];
      c.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
      VKR(t.vkCreateSampler(t.dev, &c, NULL, &s4[k]));
   }
   struct vkt_buf out = vkt_buffer(&t, (NT * NO + 4096) * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf ref = vkt_buffer(&t, NT * NO * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct layout_set big = mkset(&t, NT, NC, s, s4, views, &out);
   struct layout_set small = mkset(&t, NV, 12, s, s4, views, &ref);
   VkPipeline cbig = mkcomp(&t, "bigtex.comp", big.pl), csmall = mkcomp(&t, "bigtex.comp", small.pl);
   VkPipeline pbig = mkcomp(&t, "bigtexp.comp", big.pl);
   VkPipeline gbig = vkt_graphics(&t, "bigtex.vert", "bigtex.frag", VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FORMAT_R32G32B32A32_SFLOAT, big.pl);
   struct vkt_target tg[2 * NV];
   for (int i = 0; i < 2 * NV; i++) tg[i] = vkt_target(&t, 32, 32, VK_FORMAT_R32G32B32A32_SFLOAT, 16);
   VkQueryPoolCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 16 };
   VkQueryPool qp; VKR(t.vkCreateQueryPool(t.dev, &qci, NULL, &qp));
   cb = vkt_begin(&t);
   t.vkCmdResetQueryPool(cb, qp, 0, 16);
   uint32_t pcb[5] = { NT, NT, NC, NC, 0 }, pcs[5] = { NT, NV, 12, NC, 0 };
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cbig);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, big.pl, 0, 1, &big.s, 0, NULL);
   t.vkCmdPushConstants(cb, big.pl, VK_SHADER_STAGE_ALL, 0, 20, pcb);
   t.vkCmdDispatch(cb, (NT + 63) / 64, 1, 1);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, csmall);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, small.pl, 0, 1, &small.s, 0, NULL);
   t.vkCmdPushConstants(cb, small.pl, VK_SHADER_STAGE_ALL, 0, 20, pcs);
   t.vkCmdDispatch(cb, (NT + 63) / 64, 1, 1);
   /* cost per sample: hardware index 0 and far index 600, 3 times each */
   VkMemoryBarrier cm = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT };
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pbig);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, big.pl, 0, 1, &big.s, 0, NULL);
   for (int r = 0; r < 6; r++) {
      uint32_t pp[5] = { 0, 0, 0, 0, r & 1 ? 600 : 0 };
      t.vkCmdPushConstants(cb, big.pl, VK_SHADER_STAGE_ALL, 0, 20, pp);
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &cm, 0, NULL, 0, NULL);
      t.vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qp, 2 * r);
      t.vkCmdDispatch(cb, 64, 1, 1);
      t.vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 2 * r + 1);
   }
   for (int i = 0; i < 2 * NV; i++) {
      VkClearColorValue cv = { .float32 = { 0, 0, 0, 0 } };
      vkt_begin_render(&t, cb, &tg[i], &cv);
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gbig);
      t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, big.pl, 0, 1, &big.s, 0, NULL);
      uint32_t pg[5] = { 0, 0, 0, 0, i < NV ? (uint32_t)i : 600u + (uint32_t)(i - NV) };
      t.vkCmdPushConstants(cb, big.pl, VK_SHADER_STAGE_ALL, 0, 20, pg);
      t.vkCmdDraw(cb, 3, 1, 0, 0);
      vkt_end_render(&t, cb, &tg[i]);
   }
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   vkt_submit(&t, cb);
   if (t.gpu) {
      const float *o = out.map, *e = ref.map;
      int bad[NO] = { 0 };
      double maxd[NO] = { 0 };
      for (uint32_t k = 0; k < NT; k++)
         for (int j = 0; j < NO; j++) {
            const float *g = o + (k * NO + j) * 4, *x = e + (k * NO + j) * 4;
            double d = 0;
            for (int c = 0; c < 4; c++) d = fmax(d, fabs((double)g[c] - x[c]));
            /* exact-texel results (fetch, size, levels): within 1e-3, a quarter of
             * an 8-bit step; the sRGB and 10-bit decodes may round differently
             * from the hardware table (both inside Vulkan's conversion
             * precision); size/levels are exact integers anyway */
            const double tol = j <= 1 || j == 4 || j == 5 || j == 10 ? 1e-3 : 0.02;
            if (d > maxd[j]) maxd[j] = d;
            checks++;
            if (!(d <= tol)) {
               if (bad[j]++ < 3)
                  VKT_CHECK(0, "%s index %u (view %u): got %g %g %g %g hardware %g %g %g %g", what[j], k, k % NV,
                            g[0], g[1], g[2], g[3], x[0], x[1], x[2], x[3]);
               else vkt_fail++;
            }
         }
      for (int j = 0; j < NO; j++) printf("%-26s max |far - hardware| %.5f, %d bad\n", what[j], maxd[j], bad[j]);
      /* fragment implicit LOD */
      for (int v = 0; v < NV; v++) {
         const float *a = tg[v].rb.map, *b = tg[NV + v].rb.map;
         double d = 0;
         for (int i = 0; i < 32 * 32 * 4; i++) d = fmax(d, fabs((double)a[i] - b[i]));
         checks++;
         printf("FS implicit LOD view %d: max |far - hardware| %.5f\n", v, d);
         VKT_CHECK(d <= 0.03, "FS implicit LOD view %d differs by %g", v, d);
      }
      uint64_t ts[12];
      VKR(t.vkGetQueryPoolResults(t.dev, qp, 0, 12, sizeof(ts), ts, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
      double best[2] = { 1e30, 1e30 };
      for (int r = 0; r < 6; r++) best[r & 1] = fmin(best[r & 1], (double)(ts[2 * r + 1] - ts[2 * r]) * t.props.limits.timestampPeriod);
      const double ns = 64.0 * 64.0 * 256.0;
      printf("cost per sample: hardware %.3f ns, far (software sampler) %.3f ns, ratio %.1fx\n",
             best[0] / ns, best[1] / ns, best[1] / best[0]);
   }
   return vkt_done(&t, "bigtex", checks);
}

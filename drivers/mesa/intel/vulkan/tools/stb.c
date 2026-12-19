/* Storage texel buffer stores through a descriptor array of 8 (RGBA32F), from compute
 * (nonuniform index and a uniform loop) and from the fragment stage (nonuniform index).
 *   stb ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#define NB 8
#define NT 16
int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   struct vkt_buf b[NB]; VkBufferView bv[NB];
   for (int k = 0; k < NB; k++) {
      b[k] = vkt_buffer(&t, NT * 16, VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT);
      VkBufferViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, .buffer = b[k].b, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .range = VK_WHOLE_SIZE };
      VKR(t.vkCreateBufferView(t.dev, &vci, NULL, &bv[k]));
   }
   VkDescriptorSetLayoutBinding bd[2] = {
      { 0, VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, NB, VK_SHADER_STAGE_ALL, NULL },
      { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = bd };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 4 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
      .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(&t, "stb.comp"), .pName = "main" } };
   VkPipeline cp; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp));
   VkPipeline gp = vkt_graphics(&t, "stb.vert", "stb.frag", VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_FORMAT_R8G8B8A8_UNORM, pl);
   VkPipeline rp = vkt_graphics(&t, "stbr.vert", "stbr.frag", VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_FORMAT_R8G8B8A8_UNORM, pl);
   VkPipeline up = vkt_graphics(&t, "stbu.vert", "stbr.frag", VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_FORMAT_R8G8B8A8_UNORM, pl);
   if (getenv("VKT_COMPILE_ONLY"))   /* shader dumps without running anything */
      return vkt_done(&t, "stb", checks);
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, NB }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   VkWriteDescriptorSet w = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = NB,
      .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, .pTexelBufferView = bv };
   t.vkUpdateDescriptorSets(t.dev, 1, &w, 0, NULL);
   struct vkt_buf ob = vkt_buffer(&t, 128 * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   VkDescriptorBufferInfo obi = { ob.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w1 = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = 1,
      .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &obi };
   t.vkUpdateDescriptorSets(t.dev, 1, &w1, 0, NULL);
   struct vkt_target tg = vkt_target(&t, 64, 1, VK_FORMAT_R8G8B8A8_UNORM, 4);
   for (int run = 0; run < 5; run++) {
      for (int k = 0; k < NB; k++) memset(b[k].map, 0, NT * 16);
      if (run >= 3) for (int g = 0; g < 64; g++) { float *p = (float *)b[g % 8].map + (g / 8) * 4; p[0] = 0.125f * g; p[1] = g % 8; p[2] = 0.75f; p[3] = 2.0f; }
      memset(ob.map, 0, 128 * 16);
      VkCommandBuffer cb = vkt_begin(&t);
      if (run < 2) {
         uint32_t mode = run;
         t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
         t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
         t.vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &mode);
         t.vkCmdDispatch(cb, 2, 1, 1);
      } else {
         VkClearColorValue cc = { 0 };
         vkt_begin_render(&t, cb, &tg, &cc);
         t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, run == 4 ? up : run == 3 ? rp : gp);
         t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &ds, 0, NULL);
         t.vkCmdDraw(cb, 64, 1, 0, 0);
         vkt_end_render(&t, cb, &tg);
      }
      VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
      vkt_submit(&t, cb);
      if (!t.gpu) continue;
      if (run >= 3) {
         for (int g = 0; g < 64; g++) for (int st = 0; st < 2; st++) {
            float *p = (float *)ob.map + (st * 64 + g) * 4;
            if (run == 4 && st == 1) {   /* vertex stage reads buffer 3, texel g / 8 */
               const int e = (g / 8) * 8 + 3;
               checks++;
               VKT_CHECK(p[0] == 0.125f * e && p[1] == 3 && p[2] == 0.75f && p[3] == 2.0f,
                         "vertex constant-index imageLoad texel %d: %g %g %g %g", g, p[0], p[1], p[2], p[3]);
               continue;
            }
            checks++;
            VKT_CHECK(p[0] == 0.125f * g && p[1] == g % 8 && p[2] == 0.75f && p[3] == 2.0f, "%s imageLoad texel %d: %g %g %g %g",
                      st ? "vertex" : "fragment", g, p[0], p[1], p[2], p[3]);
         }
         continue;
      }
      const int n = run < 2 ? 128 : 64;
      for (int g = 0; g < n; g++) {
         float *p = (float *)b[g % 8].map + (g / 8) * 4;
         float e2 = run < 2 ? 0.5f : 0.25f;
         checks++;
         VKT_CHECK(p[0] == g && p[1] == g % 8 && p[2] == e2 && p[3] == 1.0f, "%s texel %d (buffer %d): %g %g %g %g",
                   run == 0 ? "compute nonuniform" : run == 1 ? "compute loop" : "fragment nonuniform", g, g % 8, p[0], p[1], p[2], p[3]);
      }
   }
   return vkt_done(&t, "stb", checks);
}

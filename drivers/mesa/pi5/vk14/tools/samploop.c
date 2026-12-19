/* Repro of dEQP-VK.descriptor_indexing.sampler_*in_loop* (device lost with
 * patch 0035's reduction pass): a loop with push-constant bounds, the index
 * read from a texel buffer, a separate VK_DESCRIPTOR_TYPE_SAMPLER array of 16
 * indexed non-uniformly and one texture. Shapes: fragment shader with
 * implicit LOD (tex), fragment with explicit LOD (lod), compute with explicit
 * LOD and a really divergent index (comp). Every sampler and texel gives the
 * same colour, so the result must be that colour. Each shape runs in its
 * own child process (a lost device only loses that shape). The bisect
 * variants went with the debug hooks (patch 0067).
 *   samploop ICD SPV_DIR    (VKT_GPU=1; SAMPLOOP lines are the result)
 */
#include "vkt.h"
#include <math.h>
#include <sys/wait.h>
#include <unistd.h>

#define NS 16
static const int iter_vals[16] = { 3, 7, 1, 12, 0, 5, 9, 13, 2, 11, 4, 8, 6, 10, 13, 1 };
static const uint8_t colour[4] = { 128, 64, 192, 255 };

/* 0 ok, 1 wrong; exits 3 on a Vulkan error (lost device) */
static int run(int argc, char **argv, int shape)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);

   /* texture: 4x4 RGBA8, every texel the colour */
   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
      .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = { 4, 4, 1 }, .mipLevels = 1, .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
   VkImage img; VKR(t.vkCreateImage(t.dev, &ici, NULL, &img));
   VkMemoryRequirements mr; t.vkGetImageMemoryRequirements(t.dev, img, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
                                .memoryTypeIndex = vkt_memtype(&t, mr.memoryTypeBits, 0) };
   VkDeviceMemory mem; VKR(t.vkAllocateMemory(t.dev, &mai, NULL, &mem));
   VKR(t.vkBindImageMemory(t.dev, img, mem, 0));
   struct vkt_buf up = vkt_buffer(&t, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   for (int k = 0; k < 16; k++) memcpy((uint8_t *)up.map + 4 * k, colour, 4);
   VkCommandBuffer cb = vkt_begin(&t);
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = img, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   VkBufferImageCopy c = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { 4, 4, 1 } };
   t.vkCmdCopyBufferToImage(cb, up.b, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
   ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
   ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; ib.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   vkt_submit(&t, cb);
   VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img,
      .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
   VkImageView view; VKR(t.vkCreateImageView(t.dev, &vci, NULL, &view));

   VkSampler smp[NS];
   for (int k = 0; k < NS; k++) {
      VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
         .magFilter = k & 1 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST, .minFilter = k & 2 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
         .addressModeU = k & 4 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
         .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE };
      VKR(t.vkCreateSampler(t.dev, &sci, NULL, &smp[k]));
   }

   struct vkt_buf ib_buf = vkt_buffer(&t, sizeof(iter_vals), VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT);
   memcpy(ib_buf.map, iter_vals, sizeof(iter_vals));
   VkBufferViewCreateInfo bvci = { .sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, .buffer = ib_buf.b,
      .format = VK_FORMAT_R32_SINT, .range = VK_WHOLE_SIZE };
   VkBufferView bv; VKR(t.vkCreateBufferView(t.dev, &bvci, NULL, &bv));
   struct vkt_buf out = vkt_buffer(&t, 64 * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);

   const VkShaderStageFlags st = shape == 2 ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
   VkDescriptorSetLayoutBinding b[4] = {
      { 0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, st, NULL },
      { 1, VK_DESCRIPTOR_TYPE_SAMPLER, NS, st, NULL },
      { 2, VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1, st, NULL },
      { 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, st, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 4, .pBindings = b };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { .stageFlags = st, .size = 8 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkDescriptorPoolSize ps[4] = { { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1 }, { VK_DESCRIPTOR_TYPE_SAMPLER, NS },
      { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 4, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   VkDescriptorImageInfo ti = { VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL }, si[NS];
   for (int k = 0; k < NS; k++) si[k] = (VkDescriptorImageInfo){ smp[k], VK_NULL_HANDLE, 0 };
   VkDescriptorBufferInfo obi = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w[4] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &ti },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = NS,
        .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER, .pImageInfo = si },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 2, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, .pTexelBufferView = &bv },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 3, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &obi } };
   t.vkUpdateDescriptorSets(t.dev, 4, w, 0, NULL);
   const int32_t push[2] = { 2, 14 };

   int bad = 0;
   if (shape == 2) {
      VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
         .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                    .module = vkt_shader(&t, "samploop.comp"), .pName = "main" } };
      VkPipeline p; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &p));
      cb = vkt_begin(&t);
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p);
      t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
      t.vkCmdPushConstants(cb, pl, st, 0, 8, push);
      t.vkCmdDispatch(cb, 1, 1, 1);
      vkt_submit(&t, cb);
      const float *o = out.map;
      for (int n = 0; n < 64 && t.gpu; n++)
         for (int ch = 0; ch < 4; ch++)
            bad += fabsf(o[n * 4 + ch] - colour[ch] / 255.0f) > 2.0f / 255;
   } else {
      struct vkt_target tg = vkt_target(&t, 16, 16, VK_FORMAT_R8G8B8A8_UNORM, 4);
      VkPipeline p = vkt_graphics(&t, "samploop.vert", shape ? "samploop_lod.frag" : "samploop_tex.frag",
                                  VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FORMAT_R8G8B8A8_UNORM, pl);
      cb = vkt_begin(&t);
      VkClearColorValue clear = { .float32 = { 0, 0, 0, 0 } };
      vkt_begin_render(&t, cb, &tg, &clear);
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
      t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &ds, 0, NULL);
      t.vkCmdPushConstants(cb, pl, st, 0, 8, push);
      t.vkCmdDraw(cb, 3, 1, 0, 0);
      vkt_end_render(&t, cb, &tg);
      vkt_submit(&t, cb);
      const uint8_t *px = tg.rb.map;
      for (int n = 0; n < 256 && t.gpu; n++)
         for (int ch = 0; ch < 4; ch++)
            bad += abs(px[n * 4 + ch] - colour[ch]) > 2;
   }
   return bad ? 1 : 0;
}

int main(int argc, char **argv)
{
   static const char *shape_name[3] = { "frag-implicit", "frag-lod", "comp-lod" };
   static const char *dbg[] = { NULL };
   int checks = 0, fail = 0, lost = 0;
   for (int shape = 0; shape < 3; shape++)
      for (unsigned d = 0; d < sizeof(dbg) / sizeof(dbg[0]); d++) {
         fflush(stdout);
         pid_t pid = fork();
         if (pid == 0) {
            setenv("MESA_SHADER_CACHE_DISABLE", "true", 1);
            if (dbg[d]) setenv("V3DV_MINMAX_DEBUG", dbg[d], 1);
            _exit(run(argc, argv, shape));
         }
         int s; waitpid(pid, &s, 0);
         const int rc = WIFEXITED(s) ? WEXITSTATUS(s) : 100 + WTERMSIG(s);
         printf("SAMPLOOP %s V3DV_MINMAX_DEBUG=%s %s\n", shape_name[shape], dbg[d] ? dbg[d] : "0",
                rc == 0 ? "ok" : rc == 1 ? "WRONG" : rc == 3 ? "LOST (Vulkan error)" : "crashed");
         checks++;
         /* the default (0) must work; the bisect bits are information */
         if (!dbg[d] && rc) { fail++; printf("FAIL %s default rc=%d\n", shape_name[shape], rc); }
         lost += rc == 3;
      }
   printf("END samploop checks=%d fail=%d gpu=%d lost=%d\n", checks, fail, getenv("VKT_GPU") ? atoi(getenv("VKT_GPU")) : 0, lost);
   return fail ? 1 : 0;
}

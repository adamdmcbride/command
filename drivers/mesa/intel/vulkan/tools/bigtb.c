/* Storage texel buffers past the binding table (Command HasVK far path): 3 bindings of 300
 * update-after-bind descriptors over 5 views (lengths 100 + 37 v, offsets 256-aligned) of one
 * buffer per binding: rgba8 imageLoad + imageSize, r32ui imageAtomicAdd, rg16i imageStore.
 *   bigtb ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#define ND 300
#define NV 5
#define NO 4096u
static uint32_t hash(uint32_t x)
{
   x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x;
}
static uint32_t len(uint32_t v) { return 100 + 37 * v; }
static VkDeviceSize voff(uint32_t v) { return 1024 * v; } /* bytes; each view <= 248 * 4 B */
int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   static const VkFormat fm[3] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R32_UINT, VK_FORMAT_R16G16_SINT };
   struct vkt_buf buf[3]; VkBufferView bv[3][NV];
   for (int f = 0; f < 3; f++) {
      buf[f] = vkt_buffer(&t, voff(NV), f == 0 ? VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT : VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT);
      memset(buf[f].map, 0, voff(NV));
      for (uint32_t v = 0; v < NV; v++) {
         VkBufferViewCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, .buffer = buf[f].b, .format = fm[f],
                                       .offset = voff(v), .range = len(v) * 4 };
         VKR(t.vkCreateBufferView(t.dev, &ci, NULL, &bv[f][v]));
      }
   }
   for (uint32_t v = 0; v < NV; v++) {
      uint8_t *p = (uint8_t *)buf[0].map + voff(v);
      for (uint32_t x = 0; x < len(v); x++) { p[4*x] = x; p[4*x+1] = v * 40; p[4*x+2] = 255 - x; p[4*x+3] = x ^ 0x5a; }
   }
   memset(buf[2].map, 0x77, voff(NV));
   struct vkt_buf out = vkt_buffer(&t, NO * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   const VkDescriptorBindingFlags uab = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
   VkDescriptorBindingFlags bf[4] = { uab, uab, uab, 0 };
   VkDescriptorSetLayoutBindingFlagsCreateInfo bfi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, .bindingCount = 4, .pBindingFlags = bf };
   VkDescriptorSetLayoutBinding bd[4];
   for (int f = 0; f < 3; f++) bd[f] = (VkDescriptorSetLayoutBinding){ f, VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, ND, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
   bd[3] = (VkDescriptorSetLayoutBinding){ 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &bfi,
      .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, .bindingCount = 4, .pBindings = bd };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .size = 8 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 3 * ND }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
      .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(&t, "bigtb.comp"), .pName = "main" } };
   VkPipeline cp; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp));
   static VkBufferView views[3][ND];
   VkWriteDescriptorSet w[4];
   for (int f = 0; f < 3; f++) {
      for (int k = 0; k < ND; k++) views[f][k] = bv[f][k % NV];
      w[f] = (VkWriteDescriptorSet){ .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = f, .descriptorCount = ND,
                                     .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, .pTexelBufferView = views[f] };
   }
   VkDescriptorBufferInfo ob = { out.b, 0, VK_WHOLE_SIZE };
   w[3] = (VkWriteDescriptorSet){ .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 3, .descriptorCount = 1,
                                  .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &ob };
   t.vkUpdateDescriptorSets(t.dev, 4, w, 0, NULL);
   if (getenv("VKT_COMPILE_ONLY")) return vkt_done(&t, "bigtb", checks);
   uint32_t nel = 0; for (uint32_t v = 0; v < NV; v++) nel += len(v);
   uint32_t pc[3][2] = { { 0, NO }, { 1, NO }, { 2, nel } };
   static uint32_t got[NO * 4];
   for (int m = 0; m < 3; m++) {
      VkCommandBuffer cb = vkt_begin(&t);
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
      t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
      t.vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 8, pc[m]);
      t.vkCmdDispatch(cb, (pc[m][1] + 63) / 64, 1, 1);
      VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
      vkt_submit(&t, cb);
      if (m == 0) memcpy(got, out.map, sizeof(got));
   }
   if (t.gpu) {
      int bad = 0;
      static uint32_t sum[NV][256];
      for (uint32_t j = 0; j < NO; j++) {
         uint32_t h = hash(j), k = h % ND, v = k % NV, x = (h >> 9) % len(v);
         uint32_t e = (x & 255) | (((v * 40) & 255) << 8) | (((255 - x) & 255) << 16) | (((x ^ 0x5a) & 255) << 24);
         checks += 2;
         if (got[j*4] != e || got[j*4+1] != len(v)) { vkt_fail++; if (bad++ < 10) printf("FAIL load j %u desc %u x %u: %08x size %u want %08x %u\n", j, k, x, got[j*4], got[j*4+1], e, len(v)); }
         sum[v][x] += 1 + (j & 3);
      }
      for (uint32_t v = 0; v < NV; v++) {
         const uint32_t *a = (uint32_t *)((uint8_t *)buf[1].map + voff(v));
         const int16_t *r = (int16_t *)((uint8_t *)buf[2].map + voff(v));
         for (uint32_t x = 0; x < len(v); x++) {
            checks += 2;
            if (a[x] != sum[v][x]) { vkt_fail++; if (bad++ < 20) printf("FAIL atomic view %u x %u: %u want %u\n", v, x, a[x], sum[v][x]); }
            if (r[2*x] != (int)x - 300 || r[2*x+1] != (int)v * -7) { vkt_fail++; if (bad++ < 30) printf("FAIL rg16i store view %u x %u: %d %d\n", v, x, r[2*x], r[2*x+1]); }
         }
         /* past the view: untouched */
         checks++;
         if (r[2*len(v)] != 0x7777) { vkt_fail++; printf("FAIL rg16i store past view %u: %04x\n", v, (uint16_t)r[2*len(v)]); }
      }
   }
   return vkt_done(&t, "bigtb", checks);
}

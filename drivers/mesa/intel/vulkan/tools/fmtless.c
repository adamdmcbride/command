/* Storage image reads without a format (shaderStorageImageReadWithoutFormat): for each storage
 * format, 1D/2D/3D images filled with a known texel, a shader loads, stores and loads again
 * (the Slang rw-texture-simple pattern), checked against a CPU encode/decode of the format.
 *   fmtless ICD SPV_DIR   (VKT_GPU=1 checks) */
#include "vkt.h"
#include <math.h>
enum ty { F, UF, UN, SN, UI, SI };
struct fmt { VkFormat vk; const char *name; enum ty ty; unsigned bits[4]; };
static const struct fmt fmts[] = {
   { VK_FORMAT_R32_SFLOAT, "R32F", F, { 32 } },
   { VK_FORMAT_R32G32_SFLOAT, "RG32F", F, { 32, 32 } },
   { VK_FORMAT_R32G32B32A32_SFLOAT, "RGBA32F", F, { 32, 32, 32, 32 } },
   { VK_FORMAT_R16_SFLOAT, "R16F", F, { 16 } },
   { VK_FORMAT_R16G16_SFLOAT, "RG16F", F, { 16, 16 } },
   { VK_FORMAT_R16G16B16A16_SFLOAT, "RGBA16F", F, { 16, 16, 16, 16 } },
   { VK_FORMAT_B10G11R11_UFLOAT_PACK32, "R11G11B10F", UF, { 11, 11, 10 } },
   { VK_FORMAT_R8_UNORM, "R8", UN, { 8 } },
   { VK_FORMAT_R8G8_UNORM, "RG8", UN, { 8, 8 } },
   { VK_FORMAT_R8G8B8A8_UNORM, "RGBA8", UN, { 8, 8, 8, 8 } },
   { VK_FORMAT_R16G16B16A16_UNORM, "RGBA16", UN, { 16, 16, 16, 16 } },
   { VK_FORMAT_A2B10G10R10_UNORM_PACK32, "RGB10A2", UN, { 10, 10, 10, 2 } },
   { VK_FORMAT_R8G8B8A8_SNORM, "RGBA8_SNORM", SN, { 8, 8, 8, 8 } },
   { VK_FORMAT_R16G16_SNORM, "RG16_SNORM", SN, { 16, 16 } },
   { VK_FORMAT_R32_UINT, "R32UI", UI, { 32 } },
   { VK_FORMAT_R32G32B32A32_UINT, "RGBA32UI", UI, { 32, 32, 32, 32 } },
   { VK_FORMAT_R16G16B16A16_UINT, "RGBA16UI", UI, { 16, 16, 16, 16 } },
   { VK_FORMAT_R8G8B8A8_UINT, "RGBA8UI", UI, { 8, 8, 8, 8 } },
   { VK_FORMAT_R8_UINT, "R8UI", UI, { 8 } },
   { VK_FORMAT_A2B10G10R10_UINT_PACK32, "RGB10A2UI", UI, { 10, 10, 10, 2 } },
   { VK_FORMAT_R32_SINT, "R32I", SI, { 32 } },
   { VK_FORMAT_R32G32_SINT, "RG32I", SI, { 32, 32 } },
   { VK_FORMAT_R16G16B16A16_SINT, "RGBA16I", SI, { 16, 16, 16, 16 } },
   { VK_FORMAT_R8G8B8A8_SINT, "RGBA8I", SI, { 8, 8, 8, 8 } },
};
#define NF (sizeof(fmts) / sizeof(fmts[0]))
static uint32_t f2h(float f)
{
   uint32_t u; memcpy(&u, &f, 4);
   uint32_t s = (u >> 16) & 0x8000; int e = (int)((u >> 23) & 0xff) - 127 + 15; uint32_t m = (u >> 13) & 0x3ff;
   if ((u & 0x7fffffff) == 0) return s;
   return s | ((uint32_t)e << 10) | m;
}
static float h2f(uint32_t h)
{
   uint32_t e = (h >> 10) & 0x1f, m = h & 0x3ff; float v;
   if (!e) v = ldexpf((float)m, -24); else v = ldexpf((float)(m | 0x400), (int)e - 25);
   return h & 0x8000 ? -v : v;
}
/* unsigned small float with b mantissa+exponent bits (11 or 10): 5-bit exponent */
static uint32_t f2uf(float f, unsigned b)
{
   if (f <= 0) return 0;
   uint32_t h = f2h(f);
   return (h >> (15 - b)) & ((1u << b) - 1);
}
static float uf2f(uint32_t v, unsigned b) { return h2f(v << (15 - b)); }
static uint32_t enc(const struct fmt *ft, unsigned c, double v)
{
   unsigned n = ft->bits[c]; uint64_t mask = n == 32 ? 0xffffffffull : (1ull << n) - 1;
   switch (ft->ty) {
   case F: if (n == 32) { float f = (float)v; uint32_t u; memcpy(&u, &f, 4); return u; } return f2h((float)v);
   case UF: return f2uf((float)v, n);
   case UN: return (uint32_t)lrint(fmin(fmax(v, 0), 1) * (double)mask);
   case SN: return (uint32_t)((int64_t)lrint(fmin(fmax(v, -1), 1) * (double)(mask >> 1)) & mask);
   case UI: return (uint32_t)((uint64_t)(int64_t)v & mask);
   default: return (uint32_t)((uint64_t)(int64_t)v & mask);
   }
}
static double dec(const struct fmt *ft, unsigned c, uint32_t r)
{
   unsigned n = ft->bits[c]; uint64_t mask = n == 32 ? 0xffffffffull : (1ull << n) - 1;
   switch (ft->ty) {
   case F: if (n == 32) { float f; memcpy(&f, &r, 4); return f; } return h2f(r);
   case UF: return uf2f(r, n);
   case UN: return (double)r / (double)mask;
   case SN: { int64_t s = (int64_t)((uint64_t)r << (64 - n)) >> (64 - n);
              return fmax((double)s / (double)(mask >> 1), -1.0); }
   case UI: return (double)r;
   default: { int64_t s = (int64_t)((uint64_t)r << (64 - n)) >> (64 - n); return (double)s; }
   }
}
static unsigned cpp(const struct fmt *ft) { unsigned t = 0; for (int c = 0; c < 4; c++) t += ft->bits[c]; return t / 8; }
static void pack(const struct fmt *ft, const double v[4], uint8_t *out)
{
   uint8_t buf[16] = { 0 }; unsigned bit = 0;
   for (unsigned c = 0; c < 4 && ft->bits[c]; c++) {
      uint64_t r = enc(ft, c, v[c]);
      for (unsigned k = 0; k < ft->bits[c]; k++, bit++)
         if ((r >> k) & 1) buf[bit / 8] |= (uint8_t)(1u << (bit % 8));
   }
   memcpy(out, buf, cpp(ft));
}
/* what a load returns: missing channels (0, 0, 0, 1) */
static void expect(const struct fmt *ft, const double v[4], double e[4])
{
   for (unsigned c = 0; c < 4; c++) {
      if (!ft->bits[c]) { e[c] = c == 3 ? 1 : 0; continue; }
      e[c] = dec(ft, c, enc(ft, c, v[c]));
   }
}
int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   VkPhysicalDeviceFeatures pf; t.vkGetPhysicalDeviceFeatures(t.pd, &pf);
   printf("shaderStorageImageReadWithoutFormat %u\n", pf.shaderStorageImageReadWithoutFormat);
   checks++;
   VKT_CHECK(pf.shaderStorageImageReadWithoutFormat, "shaderStorageImageReadWithoutFormat off");
   VkDescriptorSetLayoutBinding bd[4] = {
      { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 4, .pBindings = bd };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .size = 16 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   const char *spv[3] = { "fmtless.comp", "fmtlessi.comp", "fmtlessu.comp" };
   const char *rspv[3] = { "fmtlessr.comp", "fmtlessri.comp", "fmtlessru.comp" };
   VkPipeline pipe[3], rpipe[3];
   for (int k = 0; k < 3; k++) {
      VkComputePipelineCreateInfo rci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
         .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(&t, rspv[k]), .pName = "main" } };
      VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &rci, NULL, &rpipe[k]));
      VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
         .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = vkt_shader(&t, spv[k]), .pName = "main" } };
      VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &pipe[k]));
   }
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 6 * NF }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * NF } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 2 * NF, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   struct vkt_buf out = vkt_buffer(&t, NF * 24 * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(out.map, 0xcd, NF * 24 * 16);
   struct vkt_buf out2 = vkt_buffer(&t, NF * 24 * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(out2.map, 0xcd, NF * 24 * 16);
   struct vkt_buf up = vkt_buffer(&t, 65536, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   int skip[NF] = { 0 };
   double init[NF][4], wv[NF][4];
   VkCommandBuffer cb = vkt_begin(&t);
   for (unsigned f = 0; f < NF; f++) {
      const struct fmt *ft = &fmts[f];
      VkFormatProperties3 fp3 = { .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3 };
      VkFormatProperties2 fp2 = { .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, .pNext = &fp3 };
      t.vkGetPhysicalDeviceFormatProperties2(t.pd, ft->vk, &fp2);
      const VkFormatFeatureFlags2 need = VK_FORMAT_FEATURE_2_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_2_STORAGE_READ_WITHOUT_FORMAT_BIT |
                                         VK_FORMAT_FEATURE_2_STORAGE_WRITE_WITHOUT_FORMAT_BIT;
      if ((fp3.optimalTilingFeatures & need) != need) {
         printf("format %s: not storage/formatless (features 0x%llx)\n", ft->name, (unsigned long long)fp3.optimalTilingFeatures);
         skip[f] = 1;
         continue;
      }
      const int isint = ft->ty == UI || ft->ty == SI;
      static const double fi[4] = { 1, 0.5, 0.25, 0.75 }, sni[4] = { -0.5, 1, -1, 0.25 };
      static const double ii[4] = { 7, 3, 11, 1 }, si[4] = { -5, 7, -1, 2 };
      static const double fw[4] = { 0.25, 0.125, 0.0625, 0.1875 }, iw[4] = { 3, 2, 5, 1 };
      const double *iv = ft->ty == SN ? sni : ft->ty == SI ? si : isint ? ii : fi;
      memcpy(init[f], iv, sizeof(init[f]));
      memcpy(wv[f], isint ? iw : fw, sizeof(wv[f]));
      uint8_t texel[16]; pack(ft, iv, texel);
      const unsigned tsz = cpp(ft);
      VkImageView views[3];
      for (int d = 0; d < 3; d++) {
         VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = (VkImageType)d, .format = ft->vk,
            .extent = { 4, d >= 1 ? 4 : 1, d == 2 ? 4 : 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = 1, .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
         VkImage img; VKR(t.vkCreateImage(t.dev, &ici, NULL, &img));
         VkMemoryRequirements mr; t.vkGetImageMemoryRequirements(t.dev, img, &mr);
         VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = vkt_memtype(&t, mr.memoryTypeBits, 0) };
         VkDeviceMemory im; VKR(t.vkAllocateMemory(t.dev, &mai, NULL, &im)); VKR(t.vkBindImageMemory(t.dev, img, im, 0));
         VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .image = img,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .subresourceRange = { 1, 0, 1, 0, 1 } };
         t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
         VkBufferImageCopy r = { .imageSubresource = { 1, 0, 0, 1 }, .imageExtent = ici.extent };
         /* one upload region per (format, dim) */
         static unsigned off = 0;
         const unsigned n = ici.extent.width * ici.extent.height * ici.extent.depth;
         if (off + n * tsz > up.size) { printf("upload buffer too small\n"); exit(2); }
         for (unsigned k = 0; k < n; k++) memcpy((uint8_t *)up.map + off + k * tsz, texel, tsz);
         r.bufferOffset = off; off = (off + n * tsz + 15) & ~15u;
         t.vkCmdCopyBufferToImage(cb, up.b, img, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
         VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img, .viewType = (VkImageViewType)d,
            .format = ft->vk, .subresourceRange = { 1, 0, 1, 0, 1 } };
         VKR(t.vkCreateImageView(t.dev, &vci, NULL, &views[d]));
      }
      VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
      VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
      VkDescriptorImageInfo ii3[3];
      for (int d = 0; d < 3; d++) ii3[d] = (VkDescriptorImageInfo){ VK_NULL_HANDLE, views[d], VK_IMAGE_LAYOUT_GENERAL };
      VkDescriptorBufferInfo bi = { out.b, f * 24 * 16, 24 * 16 };
      VkWriteDescriptorSet w[2] = {
         { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 3, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = ii3 },
         { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 3, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi } };
      t.vkUpdateDescriptorSets(t.dev, 2, w, 0, NULL);
      VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                             .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT };
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
      const int k = ft->ty == SI ? 1 : ft->ty == UI ? 2 : 0;
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe[k]);
      t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
      union { float f[4]; int32_t i[4]; } pcv;
      for (int c = 0; c < 4; c++) { if (isint) pcv.i[c] = (int32_t)wv[f][c]; else pcv.f[c] = (float)wv[f][c]; }
      t.vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 16, &pcv);
      t.vkCmdDispatch(cb, 1, 1, 1);
      /* the same texels read again by a second dispatch after a barrier */
      VkDescriptorSet ds2; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds2));
      VkDescriptorBufferInfo bi2 = { out2.b, f * 24 * 16, 24 * 16 };
      w[0].dstSet = ds2; w[1].dstSet = ds2; w[1].pBufferInfo = &bi2;
      t.vkUpdateDescriptorSets(t.dev, 2, w, 0, NULL);
      VkMemoryBarrier cm = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                             .dstAccessMask = VK_ACCESS_SHADER_READ_BIT };
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &cm, 0, NULL, 0, NULL);
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, rpipe[k]);
      t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds2, 0, NULL);
      t.vkCmdDispatch(cb, 1, 1, 1);
   }
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   vkt_submit(&t, cb);
   if (t.gpu) {
      for (unsigned f = 0; f < NF; f++) {
         if (skip[f]) continue;
         const struct fmt *ft = &fmts[f];
         const int isint = ft->ty == UI || ft->ty == SI;
         int bad = 0;
         for (int pass = 0; pass < 2; pass++)
         for (int i = 0; i < 4; i++)
            for (int slot = pass ? 3 : 0; slot < 6; slot++) {
               double v[4], e[4];
               for (int c = 0; c < 4; c++) v[c] = slot < 3 ? init[f][c] : wv[f][c] * (i + 1);
               expect(ft, v, e);
               const uint32_t *g = (const uint32_t *)(pass ? out2.map : out.map) + ((f * 24) + i * 6 + slot) * 4;
               int ok = 1; double gv[4];
               for (int c = 0; c < 4; c++) {
                  if (isint) {
                     gv[c] = ft->ty == SI ? (double)(int32_t)g[c] : (double)g[c];
                     /* An unrepresentable integer write is undefined in Vulkan: the
                      * hardware saturates; accept a wrapped or saturated value. */
                     double wrap = e[c], sat = e[c];
                     if (ft->ty == UI && ft->bits[c] && ft->bits[c] < 32) {
                        wrap = fmod(e[c], ldexp(1, ft->bits[c]));
                        sat = fmin(v[c], ldexp(1, ft->bits[c]) - 1);
                     }
                     if (gv[c] != wrap && gv[c] != sat) ok = 0;
                  } else {
                     float x; memcpy(&x, &g[c], 4); gv[c] = x;
                     if (!(fabs(gv[c] - e[c]) <= 1e-3 + 1e-3 * fabs(e[c]))) ok = 0;
                  }
               }
               checks++;
               if (!ok && bad++ < 12)
                  VKT_CHECK(0, "%s %dD texel %d %s: got %g %g %g %g want %g %g %g %g", ft->name, slot % 3 + 1, i,
                            slot < 3 ? "first load" : pass ? "next dispatch" : "load after store", gv[0], gv[1], gv[2], gv[3], e[0], e[1], e[2], e[3]);
               else if (!ok) vkt_fail++;
            }
      }
   }
   return vkt_done(&t, "fmtless", checks);
}

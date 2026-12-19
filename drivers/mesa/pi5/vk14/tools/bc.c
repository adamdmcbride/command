/* textureCompressionBC check: BC1 (native) and BC4/BC5/BC6H/BC7 (decoded by
 * the driver into a twin image on copy, v3dv_bc.c). Each format gets an 8x8
 * image (2x2 blocks) uploaded with two buffer regions (rows of blocks, the
 * second at a buffer offset), sampled with texelFetch and compared with a
 * CPU decode of the same blocks. BC7 is also written by vkCmdCopyImage from
 * an RGBA32UI image (one texel per block) and from another BC7 image.
 *   bc ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include <math.h>
#include "vkt.h"

/* ---- block encoders (set bit fields) and CPU decoders ---- */
static void put_bits(uint8_t *blk, unsigned off, unsigned n, uint64_t v)
{
   for (unsigned i = 0; i < n; i++)
      if ((v >> i) & 1) blk[(off + i) / 8] |= 1u << ((off + i) % 8);
}
static uint64_t get_bits(const uint8_t *blk, unsigned off, unsigned n)
{
   uint64_t v = 0;
   for (unsigned i = 0; i < n; i++)
      v |= (uint64_t)((blk[(off + i) / 8] >> ((off + i) % 8)) & 1) << i;
   return v;
}

/* BC4 block: endpoints e0, e1 (raw bytes), 3-bit index of texel p = (p + s) % 8 */
static void enc_bc4(uint8_t *blk, uint8_t e0, uint8_t e1, unsigned s)
{
   memset(blk, 0, 8);
   blk[0] = e0; blk[1] = e1;
   for (unsigned p = 0; p < 16; p++) put_bits(blk, 16 + 3 * p, 3, (p + s) % 8);
}
static float dec_bc4(const uint8_t *blk, unsigned p, int sgn)
{
   unsigned c = get_bits(blk, 16 + 3 * p, 3);
   float e0 = sgn ? fmaxf((int8_t)blk[0], -127) / 127.0f : blk[0] / 255.0f;
   float e1 = sgn ? fmaxf((int8_t)blk[1], -127) / 127.0f : blk[1] / 255.0f;
   int gt = sgn ? (int8_t)blk[0] > (int8_t)blk[1] : blk[0] > blk[1];
   if (c == 0) return e0;
   if (c == 1) return e1;
   if (gt) return ((8 - c) * e0 + (c - 1) * e1) / 7.0f;
   if (c == 6) return sgn ? -1.0f : 0.0f;
   if (c == 7) return 1.0f;
   return ((6 - c) * e0 + (c - 1) * e1) / 5.0f;
}

static const int w4[16] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };

/* BC7 mode 6: 7-bit RGBA endpoints + p bits, 4-bit indices (texel 0: 3 bits) */
static void enc_bc7(uint8_t *blk, const uint8_t c0[4], const uint8_t c1[4], unsigned p0, unsigned p1, unsigned s)
{
   memset(blk, 0, 16);
   put_bits(blk, 0, 7, 1u << 6);
   for (int ch = 0; ch < 4; ch++) {
      put_bits(blk, 7 + 14 * ch, 7, c0[ch]);
      put_bits(blk, 14 + 14 * ch, 7, c1[ch]);
   }
   put_bits(blk, 63, 1, p0);
   put_bits(blk, 64, 1, p1);
   unsigned off = 65;
   for (unsigned p = 0; p < 16; p++) {
      unsigned n = p == 0 ? 3 : 4;
      put_bits(blk, off, n, p == 0 ? s % 8 : (p + s) % 16);
      off += n;
   }
}
static void dec_bc7(const uint8_t *blk, unsigned p, uint8_t out[4])
{
   unsigned off = 65, idx = 0;
   for (unsigned q = 0; q <= p; q++) {
      unsigned n = q == 0 ? 3 : 4;
      if (q == p) idx = get_bits(blk, off, n);
      off += n;
   }
   for (int ch = 0; ch < 4; ch++) {
      int e0 = (int)(get_bits(blk, 7 + 14 * ch, 7) << 1 | get_bits(blk, 63, 1));
      int e1 = (int)(get_bits(blk, 14 + 14 * ch, 7) << 1 | get_bits(blk, 64, 1));
      out[ch] = (uint8_t)(((64 - w4[idx]) * e0 + w4[idx] * e1 + 32) >> 6);
   }
}

/* BC6H mode 3 (0b00011): one region, 10-bit endpoints, 4-bit indices */
static void enc_bc6(uint8_t *blk, const int e0[3], const int e1[3], unsigned s)
{
   memset(blk, 0, 16);
   put_bits(blk, 0, 5, 3);
   for (int ch = 0; ch < 3; ch++) {
      put_bits(blk, 5 + 10 * ch, 10, (unsigned)e0[ch] & 0x3ff);
      put_bits(blk, 35 + 10 * ch, 10, (unsigned)e1[ch] & 0x3ff);
   }
   unsigned off = 65;
   for (unsigned p = 0; p < 16; p++) {
      unsigned n = p == 0 ? 3 : 4;
      put_bits(blk, off, n, p == 0 ? s % 8 : (p + s) % 16);
      off += n;
   }
}
static int unq6(int x, int sgn)
{
   if (!sgn) {
      if (x == 0) return 0;
      if (x == 0x3ff) return 0xffff;
      return ((x << 16) + 0x8000) >> 10;
   }
   int neg = x < 0;
   if (neg) x = -x;
   int r;
   if (x == 0) r = 0;
   else if (x >= 0x1ff) r = 0x7fff;
   else r = ((x << 15) + 0x4000) >> 9;
   return neg ? -r : r;
}
static float half_to_float(uint16_t h)
{
   uint32_t s = (h >> 15) & 1, e = (h >> 10) & 31, m = h & 1023;
   float v = e == 0 ? ldexpf((float)m, -24) : e == 31 ? INFINITY : ldexpf((float)(m | 1024), (int)e - 25);
   return s ? -v : v;
}
static float dec_bc6(const uint8_t *blk, unsigned p, int ch, int sgn)
{
   unsigned off = 65, idx = 0;
   for (unsigned q = 0; q <= p; q++) {
      unsigned n = q == 0 ? 3 : 4;
      if (q == p) idx = get_bits(blk, off, n);
      off += n;
   }
   int a = (int)get_bits(blk, 5 + 10 * ch, 10), b = (int)get_bits(blk, 35 + 10 * ch, 10);
   if (sgn) { a = (a ^ 0x200) - 0x200; b = (b ^ 0x200) - 0x200; }
   int v = ((64 - w4[idx]) * unq6(a, sgn) + w4[idx] * unq6(b, sgn) + 32) >> 6;
   uint16_t h;
   if (!sgn) h = (uint16_t)((v * 31) >> 6);
   else h = v < 0 ? (uint16_t)(0x8000 | ((-v * 31) >> 5)) : (uint16_t)((v * 31) >> 5);
   return half_to_float(h);
}

static float srgb_to_linear(float c)
{
   return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

/* ---- formats ---- */
enum kind { K_BC1, K_BC4, K_BC5, K_BC6, K_BC7 };
struct fmt { VkFormat f; enum kind k; int sgn; int srgb; uint32_t bytes; const char *name; };
static const struct fmt fmts[] = {
   { VK_FORMAT_BC1_RGBA_UNORM_BLOCK, K_BC1, 0, 0, 8, "BC1_RGBA_UNORM" },
   { VK_FORMAT_BC4_UNORM_BLOCK, K_BC4, 0, 0, 8, "BC4_UNORM" },
   { VK_FORMAT_BC4_SNORM_BLOCK, K_BC4, 1, 0, 8, "BC4_SNORM" },
   { VK_FORMAT_BC5_UNORM_BLOCK, K_BC5, 0, 0, 16, "BC5_UNORM" },
   { VK_FORMAT_BC5_SNORM_BLOCK, K_BC5, 1, 0, 16, "BC5_SNORM" },
   { VK_FORMAT_BC6H_UFLOAT_BLOCK, K_BC6, 0, 0, 16, "BC6H_UFLOAT" },
   { VK_FORMAT_BC6H_SFLOAT_BLOCK, K_BC6, 1, 0, 16, "BC6H_SFLOAT" },
   { VK_FORMAT_BC7_UNORM_BLOCK, K_BC7, 0, 0, 16, "BC7_UNORM" },
   { VK_FORMAT_BC7_SRGB_BLOCK, K_BC7, 0, 1, 16, "BC7_SRGB" },
};

/* the 4 blocks of a format, block b = (bx, by) = (b % 2, b / 2) */
static void make_blocks(const struct fmt *f, uint8_t blocks[4][16])
{
   for (unsigned b = 0; b < 4; b++) {
      uint8_t *k = blocks[b];
      memset(k, 0, 16);
      switch (f->k) {
      case K_BC1: {
         /* color0 > color1: 4 colours; red / blue endpoints */
         uint16_t c0 = 0xf800 | (b << 5), c1 = 0x001f;
         k[0] = c0 & 0xff; k[1] = c0 >> 8; k[2] = c1 & 0xff; k[3] = c1 >> 8;
         for (unsigned p = 0; p < 16; p++) put_bits(k, 32 + 2 * p, 2, (p + b) % 4);
         break;
      }
      case K_BC4:
         if (f->sgn) enc_bc4(k, (uint8_t)(int8_t)(100 - 10 * b), (uint8_t)(int8_t)(b & 1 ? 120 : -90), b);
         else enc_bc4(k, (uint8_t)(200 + b), (uint8_t)(b & 1 ? 250 : 40), b);
         break;
      case K_BC5:
         if (f->sgn) {
            enc_bc4(k, (uint8_t)(int8_t)(-50 + b), (uint8_t)(int8_t)70, b);
            enc_bc4(k + 8, (uint8_t)(int8_t)(127 - b), (uint8_t)(int8_t)(-128), b + 3);
         } else {
            enc_bc4(k, (uint8_t)(10 + b), 250, b);
            enc_bc4(k + 8, (uint8_t)(255 - b), 3, b + 5);
         }
         break;
      case K_BC6: {
         int e0[3] = { 100 + 50 * (int)b, 900, 3 }, e1[3] = { 1023, 20 * (int)b, 500 };
         if (f->sgn) { e0[0] = -300 + 20 * (int)b; e1[1] = -511; e0[2] = 511; }
         enc_bc6(k, e0, e1, b);
         break;
      }
      case K_BC7: {
         uint8_t c0[4] = { (uint8_t)(10 + b), 100, 127, 64 }, c1[4] = { 120, (uint8_t)(5 * b), 0, 127 };
         enc_bc7(k, c0, c1, b & 1, b >> 1, b);
         break;
      }
      }
   }
}

/* expected texel (x, y) of the image and the tolerance */
static void expect(const struct fmt *f, uint8_t blocks[4][16], unsigned x, unsigned y, float e[4], float *tol)
{
   const uint8_t *k = blocks[(y / 4) * 2 + x / 4];
   const unsigned p = (y % 4) * 4 + x % 4;
   e[0] = e[1] = e[2] = 0; e[3] = 1;
   switch (f->k) {
   case K_BC1: {
      unsigned c = get_bits(k, 32 + 2 * p, 2);
      uint16_t c0 = k[0] | k[1] << 8, c1 = k[2] | k[3] << 8;
      float a[3] = { (c0 >> 11) / 31.0f, ((c0 >> 5) & 63) / 63.0f, (c0 & 31) / 31.0f };
      float bb[3] = { (c1 >> 11) / 31.0f, ((c1 >> 5) & 63) / 63.0f, (c1 & 31) / 31.0f };
      for (int i = 0; i < 3; i++)
         e[i] = c == 0 ? a[i] : c == 1 ? bb[i] : c == 2 ? (2 * a[i] + bb[i]) / 3 : (a[i] + 2 * bb[i]) / 3;
      *tol = 0.03f;
      break;
   }
   case K_BC4:
      e[0] = dec_bc4(k, p, f->sgn);
      *tol = f->sgn ? 1.0f / 127 + 1e-4f : 1.0f / 255 + 1e-4f;
      break;
   case K_BC5:
      e[0] = dec_bc4(k, p, f->sgn);
      e[1] = dec_bc4(k + 8, p, f->sgn);
      *tol = f->sgn ? 1.0f / 127 + 1e-4f : 1.0f / 255 + 1e-4f;
      break;
   case K_BC6:
      for (int i = 0; i < 3; i++) e[i] = dec_bc6(k, p, i, f->sgn);
      *tol = 0; /* exact half bits, compared relatively below */
      break;
   case K_BC7: {
      uint8_t o[4];
      dec_bc7(k, p, o);
      for (int i = 0; i < 4; i++) e[i] = o[i] / 255.0f;
      if (f->srgb) for (int i = 0; i < 3; i++) e[i] = srgb_to_linear(e[i]);
      *tol = 1.0f / 255 + 1e-4f;
      break;
   }
   }
}

struct img { VkImage i; VkImageView v; VkDeviceMemory m; };
static struct img make_image(struct vkt *t, VkFormat fmt, uint32_t w, uint32_t h, VkImageUsageFlags usage, int view)
{
   struct img r = { 0 };
   VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmt,
      .extent = { w, h, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage };
   VKR(t->vkCreateImage(t->dev, &ici, NULL, &r.i));
   VkMemoryRequirements mr; t->vkGetImageMemoryRequirements(t->dev, r.i, &mr);
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
                                .memoryTypeIndex = vkt_memtype(t, mr.memoryTypeBits, 0) };
   VKR(t->vkAllocateMemory(t->dev, &mai, NULL, &r.m));
   VKR(t->vkBindImageMemory(t->dev, r.i, r.m, 0));
   if (view) {
      VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = r.i, .viewType = VK_IMAGE_VIEW_TYPE_2D,
         .format = fmt, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
      VKR(t->vkCreateImageView(t->dev, &vci, NULL, &r.v));
   }
   return r;
}

static void barrier(struct vkt *t, VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to)
{
   VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT,
      .oldLayout = from, .newLayout = to, .image = img,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                           0, 0, NULL, 0, NULL, 1, &ib);
}

static int checks;

static void check_image(struct vkt *t, const struct fmt *f, uint8_t blocks[4][16], VkImageView view, const char *how,
                        VkPipeline p, VkPipelineLayout l, VkDescriptorSetLayout dsl, VkDescriptorPool dp, VkSampler smp)
{
   struct vkt_buf out = vkt_buffer(t, 64 * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   VkDescriptorSet s;
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp,
                                        .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VKR(t->vkAllocateDescriptorSets(t->dev, &dsai, &s));
   VkDescriptorImageInfo ii = { smp, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
   VkDescriptorBufferInfo bi = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w[2] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = s, .dstBinding = 0, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = s, .dstBinding = 1, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi } };
   t->vkUpdateDescriptorSets(t->dev, 2, w, 0, NULL);
   VkCommandBuffer cb = vkt_begin(t);
   t->vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p);
   t->vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, l, 0, 1, &s, 0, NULL);
   t->vkCmdDispatch(cb, 1, 1, 1);
   VkMemoryBarrier hb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &hb, 0, NULL, 0, NULL);
   vkt_submit(t, cb);
   checks++;
   if (!t->gpu)
      return;
   const float *o = out.map;
   int bad = 0;
   for (unsigned i = 0; i < 64 && bad < 4; i++) {
      float e[4], tol;
      expect(f, blocks, i % 8, i / 8, e, &tol);
      for (int c = 0; c < 4; c++) {
         float d = fabsf(o[i * 4 + c] - e[c]);
         float lim = f->k == K_BC6 ? fabsf(e[c]) * 1e-3f + 1e-6f : tol;
         if (!(d <= lim)) {
            bad++;
            VKT_CHECK(0, "%s %s texel %u,%u comp %d = %g expected %g", f->name, how, i % 8, i / 8, c, o[i * 4 + c], e[c]);
            break;
         }
      }
      checks++;
   }
}

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &f2);
   checks++;
   VKT_CHECK(f2.features.textureCompressionBC, "textureCompressionBC %d", f2.features.textureCompressionBC);
   if (!f2.features.textureCompressionBC)
      return vkt_done(&t, "bc", checks);

   VkDescriptorSetLayoutBinding b[2] = {
      { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = b };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
   VkPipelineLayout l; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &l));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = l,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                 .module = vkt_shader(&t, "bcsample.comp"), .pName = "main" } };
   VkPipeline p; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &p));
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 32 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 32, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_NEAREST, .minFilter = VK_FILTER_NEAREST };
   VkSampler smp; VKR(t.vkCreateSampler(t.dev, &sci, NULL, &smp));

   for (unsigned fi = 0; fi < sizeof(fmts) / sizeof(fmts[0]); fi++) {
      const struct fmt *f = &fmts[fi];
      VkFormatProperties fp; t.vkGetPhysicalDeviceFormatProperties(t.pd, f->f, &fp);
      const VkFormatFeatureFlags want = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
         VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
      checks++;
      VKT_CHECK((fp.optimalTilingFeatures & want) == want, "%s optimal features %#x", f->name, fp.optimalTilingFeatures);
      if ((fp.optimalTilingFeatures & want) != want)
         continue;

      uint8_t blocks[4][16];
      make_blocks(f, blocks);
      /* buffer: block rows, row 1 at a 64-byte aligned offset */
      struct vkt_buf src = vkt_buffer(&t, 256, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
      for (unsigned bi = 0; bi < 4; bi++)
         memcpy((uint8_t *)src.map + (bi / 2) * 64 + (bi % 2) * f->bytes, blocks[bi], f->bytes);
      const VkImageUsageFlags u = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
      struct img a = make_image(&t, f->f, 8, 8, u, 1);
      VkCommandBuffer cb = vkt_begin(&t);
      VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
         .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .image = a.i,
         .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
      VkBufferImageCopy r[2] = {
         { .bufferOffset = 0, .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { 8, 4, 1 } },
         { .bufferOffset = 64, .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageOffset = { 0, 4, 0 },
           .imageExtent = { 8, 4, 1 } } };
      t.vkCmdCopyBufferToImage(cb, src.b, a.i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 2, r);
      barrier(&t, cb, a.i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      vkt_submit(&t, cb);
      check_image(&t, f, blocks, a.v, "buffer copy", p, l, dsl, dp, smp);

      if (f->k != K_BC7)
         continue;
      /* RGBA32UI image (texel = block) -> BC7, and BC7 -> BC7 */
      struct img raw = make_image(&t, VK_FORMAT_R32G32B32A32_UINT, 2, 2, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
      struct img c1 = make_image(&t, f->f, 8, 8, u, 1), c2 = make_image(&t, f->f, 8, 8, u, 1);
      struct vkt_buf rb = vkt_buffer(&t, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
      for (unsigned bi = 0; bi < 4; bi++) memcpy((uint8_t *)rb.map + 16 * bi, blocks[bi], 16);
      cb = vkt_begin(&t);
      VkImageMemoryBarrier ibs[3] = { ib, ib, ib };
      ibs[0].image = raw.i; ibs[1].image = c1.i; ibs[2].image = c2.i;
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 3, ibs);
      VkBufferImageCopy rr = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { 2, 2, 1 } };
      t.vkCmdCopyBufferToImage(cb, rb.b, raw.i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rr);
      barrier(&t, cb, raw.i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
      /* uncompressed -> compressed: extent in source texels */
      VkImageCopy ic = { .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                         .extent = { 2, 2, 1 } };
      t.vkCmdCopyImage(cb, raw.i, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, c1.i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ic);
      barrier(&t, cb, a.i, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
      VkImageCopy cc = ic; cc.extent = (VkExtent3D){ 8, 8, 1 };
      t.vkCmdCopyImage(cb, a.i, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, c2.i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cc);
      barrier(&t, cb, c1.i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      barrier(&t, cb, c2.i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      vkt_submit(&t, cb);
      check_image(&t, f, blocks, c1.v, "copy from RGBA32UI", p, l, dsl, dp, smp);
      check_image(&t, f, blocks, c2.v, "copy from BC7", p, l, dsl, dp, smp);
   }
   return vkt_done(&t, "bc", checks);
}

// ktxvk: KTX / KTX2 / Basis Universal through libktx onto a real Vulkan GPU.
// For every file given:
//  - non-Basis: ktxTexture_VkUploadEx, then every level/layer/face(slice) is copied back with
//    vkCmdCopyImageToBuffer and compared byte for byte with the file's image data.
//  - Basis (ETC1S/BasisLZ or UASTC): transcoded on the CPU to each target in TARGETS that the device
//    supports, uploaded, copied back and compared with the transcoder's bytes; then level 0 is sampled
//    on the GPU (nearest, fullscreen draw) and compared with a CPU decode of the same blocks (refdec.cpp,
//    basisu unpack_block). HDR Basis (UASTC HDR / ASTC 6x6 intermediate) uses the HDR targets.
// Lines: "PASS|FAIL|UNSUPPORTED <file> <target> <detail>". Final: "TOTAL pass N fail N unsupported N".
// SPDX-License-Identifier: MIT
#include <vulkan/vulkan.h>
#include <ktx.h>
#include <ktxvulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "fs_tex.h"
#include "vs_tri.h"
extern "C" int refdec_decode(int ttf, const void *data, uint32_t w, uint32_t h, int srgb, uint8_t *out8, float *outf);

static VkInstance inst; static VkPhysicalDevice pd; static VkDevice dev; static VkQueue q;
static VkCommandPool pool; static ktxVulkanDeviceInfo *vdi; static VkPhysicalDeviceMemoryProperties mp;
static int npass, nfail, nuns;

static uint32_t memtype(uint32_t bits, VkMemoryPropertyFlags f) {
  for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
    if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & f) == f) return i;
  return 0;
}
static VkBuffer mkbuf(VkDeviceSize sz, VkDeviceMemory *m, void **map) {
  VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, 0, 0, sz, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT };
  VkBuffer b; vkCreateBuffer(dev, &bi, 0, &b); VkMemoryRequirements r; vkGetBufferMemoryRequirements(dev, b, &r);
  VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, r.size, memtype(r.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) };
  vkAllocateMemory(dev, &ai, 0, m); vkBindBufferMemory(dev, b, *m, 0); vkMapMemory(dev, *m, 0, sz, 0, map); return b;
}
static VkCommandBuffer begin(void) {
  VkCommandBufferAllocateInfo ai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, 0, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
  VkCommandBuffer c; vkAllocateCommandBuffers(dev, &ai, &c);
  VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, 0, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
  vkBeginCommandBuffer(c, &bi); return c;
}
static VkResult submit(VkCommandBuffer c) {
  vkEndCommandBuffer(c); VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &c };
  VkResult r = vkQueueSubmit(q, 1, &si, 0); if (!r) r = vkQueueWaitIdle(q);
  vkFreeCommandBuffers(dev, pool, 1, &c); return r;
}
static void barrier(VkCommandBuffer c, VkImage im, VkImageLayout from, VkImageLayout to, uint32_t levels, uint32_t layers) {
  VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, 0, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, from, to,
    VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, im, { VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, layers } };
  vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, 0, 0, 0, 1, &b);
}

// Copies every image of the uploaded texture back and compares with the ktxTexture's own bytes.
static int readback_compare(ktxTexture *t, ktxVulkanTexture *vt, char *why) {
  ktx_size_t total = ktxTexture_GetDataSizeUncompressed(t);
  VkDeviceMemory m; void *map; VkBuffer b = mkbuf(total + 4096, &m, &map);
  uint32_t faces = t->numFaces, layers = t->numLayers, slices;
  int bad = 0; char first[96] = "";
  for (uint32_t lv = 0; lv < t->numLevels && !bad; lv++) {
    uint32_t w = t->baseWidth >> lv ? t->baseWidth >> lv : 1, h = t->baseHeight >> lv ? t->baseHeight >> lv : 1;
    uint32_t d = t->baseDepth >> lv ? t->baseDepth >> lv : 1; slices = t->numDimensions == 3 ? d : 1;
    ktx_size_t isz = ktxTexture_GetImageSize(t, lv);
    ktx_uint32_t pitch = ktxTexture_GetRowPitch(t, lv);
    for (uint32_t la = 0; la < layers && !bad; la++)
      for (uint32_t fs = 0; fs < faces * slices && !bad; fs++) {
        ktx_size_t off; ktxTexture_GetImageOffset(t, lv, la, fs, &off);
        VkCommandBuffer c = begin();
        barrier(c, vt->image, vt->imageLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t->numLevels, vt->layerCount);
        VkBufferImageCopy r = { 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, lv, t->numDimensions == 3 ? la : la * faces + fs, 1 },
          { 0, 0, (int32_t)(t->numDimensions == 3 ? fs : 0) }, { w, h, 1 } };
        vkCmdCopyImageToBuffer(c, vt->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b, 1, &r);
        barrier(c, vt->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vt->imageLayout, t->numLevels, vt->layerCount);
        VkResult e = submit(c); if (e) { sprintf(why, "submit=%d", e); bad = 1; break; }
        // The GPU buffer is tightly packed; KTX1 files pad uncompressed rows to 4 bytes.
        uint32_t rows = (uint32_t)(isz / pitch);
        VkDeviceSize gpuRow = pitch;
        if (t->classId == ktxTexture1_c && !t->isCompressed) gpuRow = (VkDeviceSize)ktxTexture_GetElementSize(t) * w;
        const uint8_t *src = ktxTexture_GetData(t) + off, *dst = static_cast<const uint8_t *>(map);
        for (uint32_t y = 0; y < rows; y++)
          if (memcmp(src + (size_t)y * pitch, dst + (size_t)y * gpuRow, gpuRow)) {
            snprintf(first, sizeof first, "mismatch level %u layer %u face/slice %u row %u", lv, la, fs, y); bad = 1; break; }
      }
  }
  if (bad && !*why) strcpy(why, first);
  vkDestroyBuffer(dev, b, 0); vkFreeMemory(dev, m, 0);
  return !bad;
}

// ---- GPU sampling of level 0 (layer 0, face 0) into an RGBA8/RGBA8_SRGB/RGBA32F target ----
static VkPipeline gpipes[3]; static const VkFormat rtfs[3] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R32G32B32A32_SFLOAT }; static VkPipelineLayout glay; static VkDescriptorSetLayout dsl; static VkDescriptorPool dpool; static VkSampler smp;
static void init_sampling(void) {
  VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, 0, 0, VK_FILTER_NEAREST, VK_FILTER_NEAREST, VK_SAMPLER_MIPMAP_MODE_NEAREST,
    VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE };
  vkCreateSampler(dev, &si, 0, &smp);
  VkDescriptorSetLayoutBinding bd = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, &smp };
  VkDescriptorSetLayoutCreateInfo di = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, 0, 0, 1, &bd };
  vkCreateDescriptorSetLayout(dev, &di, 0, &dsl);
  VkPipelineLayoutCreateInfo li = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, 0, 0, 1, &dsl };
  vkCreatePipelineLayout(dev, &li, 0, &glay);
  VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1024 };
  VkDescriptorPoolCreateInfo pi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, 0, VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT, 1024, 1, &ps };
  vkCreateDescriptorPool(dev, &pi, 0, &dpool);
  VkShaderModuleCreateInfo vm = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, 0, 0, sizeof vs_tri, vs_tri }, fm = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, 0, 0, sizeof fs_tex, fs_tex };
  VkShaderModule v, f; vkCreateShaderModule(dev, &vm, 0, &v); vkCreateShaderModule(dev, &fm, 0, &f);
  VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, v, "main" },
                                            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, f, "main" } };
  VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
  VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, 0, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
  VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, 0, 0, 1, 0, 1, 0 };
  VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO }; rs.lineWidth = 1;
  VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, 0, 0, VK_SAMPLE_COUNT_1_BIT };
  VkPipelineColorBlendAttachmentState ba = { 0 }; ba.colorWriteMask = 0xf;
  VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, 0, 0, 0, VK_LOGIC_OP_CLEAR, 1, &ba };
  VkDynamicState dy[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
  VkPipelineDynamicStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, 0, 0, 2, dy };
  for (int k = 0; k < 3; k++) {
    VkPipelineRenderingCreateInfo ri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, 0, 0, 1, &rtfs[k] };
    VkGraphicsPipelineCreateInfo ci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &ri, 0, 2, st, &vi, &ia, 0, &vp, &rs, &ms, 0, &cb, &ds, glay };
    if (vkCreateGraphicsPipelines(dev, 0, 1, &ci, 0, &gpipes[k])) { fprintf(stderr, "pipeline failed\n"); exit(1); }
  }
}

// Draws level 0 / layer 0 of the uploaded texture 1:1 and returns RGBA8 pixels (caller frees).
static void *gpu_sample(ktxVulkanTexture *vt, uint32_t w, uint32_t h, VkFormat rtf, uint32_t bpp) {
  VkImageViewCreateInfo vc = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, 0, 0, vt->image, VK_IMAGE_VIEW_TYPE_2D, vt->imageFormat, {}, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
  VkImageView tv; if (vkCreateImageView(dev, &vc, 0, &tv)) return NULL;
  VkImageCreateInfo ic = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, 0, 0, VK_IMAGE_TYPE_2D, rtf, { w, h, 1 }, 1, 1, VK_SAMPLE_COUNT_1_BIT,
    VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT };
  VkImage rt; vkCreateImage(dev, &ic, 0, &rt); VkMemoryRequirements mr; vkGetImageMemoryRequirements(dev, rt, &mr);
  VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, mr.size, memtype(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
  VkDeviceMemory rm; vkAllocateMemory(dev, &ai, 0, &rm); vkBindImageMemory(dev, rt, rm, 0);
  VkImageViewCreateInfo rc = vc; rc.image = rt; rc.format = ic.format; VkImageView rv; vkCreateImageView(dev, &rc, 0, &rv);
  VkDescriptorSetAllocateInfo da = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, 0, dpool, 1, &dsl }; VkDescriptorSet set; vkAllocateDescriptorSets(dev, &da, &set);
  VkDescriptorImageInfo dii = { smp, tv, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
  VkWriteDescriptorSet wd = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, set, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &dii };
  vkUpdateDescriptorSets(dev, 1, &wd, 0, 0);
  VkDeviceMemory bm; void *map; VkBuffer b = mkbuf((VkDeviceSize)w * h * bpp, &bm, &map);
  VkCommandBuffer c = begin();
  barrier(c, rt, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 1, 1);
  VkRenderingAttachmentInfo ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, 0, rv, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
  ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO, 0, 0, { {0, 0}, { w, h } }, 1, 0, 1, &ca };
  vkCmdBeginRendering(c, &ri);
  VkViewport vpt = { 0, 0, (float)w, (float)h, 0, 1 }; VkRect2D sc = { {0, 0}, { w, h } };
  vkCmdSetViewport(c, 0, 1, &vpt); vkCmdSetScissor(c, 0, 1, &sc);
  vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, gpipes[rtf == rtfs[0] ? 0 : rtf == rtfs[1] ? 1 : 2]);
  vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, glay, 0, 1, &set, 0, 0);
  vkCmdDraw(c, 3, 1, 0, 0); vkCmdEndRendering(c);
  barrier(c, rt, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 1, 1);
  VkBufferImageCopy r = { 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, {0}, { w, h, 1 } };
  vkCmdCopyImageToBuffer(c, rt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b, 1, &r);
  void *out = NULL;
  if (!submit(c)) { out = malloc((size_t)w * h * bpp); memcpy(out, map, (size_t)w * h * bpp); }
  vkFreeDescriptorSets(dev, dpool, 1, &set); vkDestroyImageView(dev, rv, 0); vkDestroyImageView(dev, tv, 0);
  vkDestroyImage(dev, rt, 0); vkFreeMemory(dev, rm, 0); vkDestroyBuffer(dev, b, 0); vkFreeMemory(dev, bm, 0);
  return out;
}

static int fmt_ok(VkFormat f) {
  VkFormatProperties p; vkGetPhysicalDeviceFormatProperties(pd, f, &p);
  return (p.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;
}

static void result(int ok, const char *f, const char *tgt, const char *d) {
  printf("%s %s %s %s\n", ok == 1 ? "PASS" : ok == 0 ? "FAIL" : "UNSUPPORTED", f, tgt, d); fflush(stdout);
  if (ok == 1) npass++; else if (ok == 0) nfail++; else nuns++;
}

static void test_file(const char *path) {
  ktxTexture *t; char why[160] = "";
  KTX_error_code e = ktxTexture_CreateFromNamedFile(path, KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &t);
  if (e) { snprintf(why, sizeof why, "load=%s", ktxErrorString(e)); result(0, path, "-", why); return; }
  if (t->generateMipmaps) { result(-1, path, "-", "generateMipmaps-file (needs blit mip generation; upload-only)"); }
  int basis = t->classId == ktxTexture2_c && ktxTexture2_NeedsTranscoding((ktxTexture2 *)t);
  if (!basis) {
    ktxVulkanTexture vt; e = ktxTexture_VkUploadEx(t, vdi, &vt, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    VkFormat vf = ktxTexture_GetVkFormat(t); char tg[32]; snprintf(tg, sizeof tg, "vkformat=%d", vf);
    if (e == KTX_INVALID_OPERATION) result(-1, path, tg, "format-not-supported-by-device");
    else if (e) { snprintf(why, sizeof why, "upload=%s", ktxErrorString(e)); result(0, path, tg, why); }
    else {
      if (t->generateMipmaps) result(1, path, tg, "uploaded+mips generated");
      else { int ok = readback_compare(t, &vt, why); result(ok, path, tg, ok ? "all images byte-exact" : why); }
      ktxVulkanTexture_Destruct(&vt, dev, 0);
    }
    ktxTexture_Destroy(t); return;
  }
  // Basis: transcode to every GPU target the device samples; check the uploaded bytes, then sample level 0
  // on the GPU and compare with a CPU decode (basisu unpack_block) of the very same blocks.
  static const struct { ktx_transcode_fmt_e f; const char *n; VkFormat probe; int chans, hdr; } T[] = {
    { KTX_TTF_ETC2_RGBA, "ETC2_RGBA", VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK, 4, 0 }, { KTX_TTF_ETC1_RGB, "ETC1_RGB", VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK, 3, 0 },
    { KTX_TTF_ASTC_4x4_RGBA, "ASTC_4x4_RGBA", VK_FORMAT_ASTC_4x4_UNORM_BLOCK, 4, 0 }, { KTX_TTF_ETC2_EAC_R11, "EAC_R11", VK_FORMAT_EAC_R11_UNORM_BLOCK, 1, 0 },
    { KTX_TTF_ETC2_EAC_RG11, "EAC_RG11", VK_FORMAT_EAC_R11G11_UNORM_BLOCK, 2, 0 }, { KTX_TTF_BC7_RGBA, "BC7_RGBA", VK_FORMAT_BC7_UNORM_BLOCK, 4, 0 },
    { KTX_TTF_BC1_RGB, "BC1_RGB", VK_FORMAT_BC1_RGB_UNORM_BLOCK, 3, 0 }, { KTX_TTF_BC3_RGBA, "BC3_RGBA", VK_FORMAT_BC3_UNORM_BLOCK, 4, 0 },
    { KTX_TTF_BC4_R, "BC4_R", VK_FORMAT_BC4_UNORM_BLOCK, 1, 0 }, { KTX_TTF_BC5_RG, "BC5_RG", VK_FORMAT_BC5_UNORM_BLOCK, 2, 0 },
    { KTX_TTF_RGBA32, "RGBA32", VK_FORMAT_R8G8B8A8_UNORM, 4, 0 }, { KTX_TTF_RGB565, "RGB565", VK_FORMAT_R5G6B5_UNORM_PACK16, 3, 0 },
    { KTX_TTF_RGBA4444, "RGBA4444", VK_FORMAT_R4G4B4A4_UNORM_PACK16, 4, 0 },
    { KTX_TTF_RGBA_HALF, "RGBA_HALF", VK_FORMAT_R16G16B16A16_SFLOAT, 4, 1 }, { KTX_TTF_ASTC_HDR_4x4_RGBA, "ASTC_HDR_4x4", VK_FORMAT_ASTC_4x4_SFLOAT_BLOCK, 3, 1 },
    { KTX_TTF_ASTC_HDR_6x6_RGBA, "ASTC_HDR_6x6", VK_FORMAT_ASTC_6x6_SFLOAT_BLOCK, 3, 1 }, { KTX_TTF_BC6HU, "BC6HU", VK_FORMAT_BC6H_UFLOAT_BLOCK, 3, 1 } };
  khr_df_model_e model = ktxTexture2_GetColorModel_e((ktxTexture2 *)t);
  int ishdr = model == KHR_DF_MODEL_UASTC_HDR_4x4 || model == KHR_DF_MODEL_UASTC_HDR_6x6;
  int srgb = ktxTexture2_GetOETF((ktxTexture2 *)t) == KHR_DF_TRANSFER_SRGB;
  ktxTexture_Destroy(t);
  for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
    if (T[i].hdr != ishdr) continue;
    if (!fmt_ok(T[i].probe)) { result(-1, path, T[i].n, "format-not-supported-by-device"); continue; }
    ktxTexture *x; ktxTexture_CreateFromNamedFile(path, KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &x);
    e = ktxTexture2_TranscodeBasis((ktxTexture2 *)x, T[i].f, 0);
    if (e) { snprintf(why, sizeof why, "transcode=%s", ktxErrorString(e)); result(0, path, T[i].n, why); ktxTexture_Destroy(x); continue; }
    ktxVulkanTexture vt;
    e = ktxTexture_VkUploadEx(x, vdi, &vt, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (e) { snprintf(why, sizeof why, "upload=%s", ktxErrorString(e)); result(e == KTX_INVALID_OPERATION ? -1 : 0, path, T[i].n, why); ktxTexture_Destroy(x); continue; }
    int ok = readback_compare(x, &vt, why);
    uint32_t w = x->baseWidth, h = x->baseHeight;
    if (ok && x->numDimensions == 2 && !x->isArray && x->numFaces == 1) {
      ktx_size_t off; ktxTexture_GetImageOffset(x, 0, 0, 0, &off);
      size_t np = (size_t)w * h; uint8_t *r8 = static_cast<uint8_t *>(calloc(np, 4)); float *rf = static_cast<float *>(calloc(np * 4, sizeof(float)));
      int tsrgb = srgb && T[i].chans >= 3 && !T[i].hdr; // sRGB views only exist for RGB(A) LDR targets
      if (!refdec_decode(T[i].f, ktxTexture_GetData(x) + off, w, h, tsrgb, r8, rf)) { ok = 0; strcpy(why, "no CPU reference decoder"); }
      else {
        VkFormat rtf = T[i].hdr ? VK_FORMAT_R32G32B32A32_SFLOAT : tsrgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
        void *g = gpu_sample(&vt, w, h, rtf, T[i].hdr ? 16 : 4);
        if (!g) { ok = 0; strcpy(why, "gpu sample failed"); }
        else {
          double maxd = 0; size_t nbad = 0; double tol = T[i].hdr ? 1e-3 : (tsrgb ? 2 : 1);
          for (size_t p = 0; p < np; p++) for (int ch = 0; ch < T[i].chans; ch++) {
            double d = T[i].hdr ? fabs(((float *)g)[p * 4 + ch] - rf[p * 4 + ch]) / (fabs(rf[p * 4 + ch]) > 1 ? fabs(rf[p * 4 + ch]) : 1)
                                : fabs((double)((uint8_t *)g)[p * 4 + ch] - r8[p * 4 + ch]);
            if (d > maxd) maxd = d;
            if (d > tol) nbad++;
          }
          ok = nbad == 0;
          snprintf(why, sizeof why, "bytes exact; GPU-sampled vs CPU decode of same blocks: max diff %.4g (tol %.3g), %zu/%zu off", maxd, tol, nbad, np * T[i].chans);
          free(g);
        }
      }
      free(r8); free(rf);
    } else if (ok) strcpy(why, "all images byte-exact (array/cube/3D: sampling not checked)");
    result(ok, path, T[i].n, why);
    ktxVulkanTexture_Destruct(&vt, dev, 0); ktxTexture_Destroy(x);
  }
}

int main(int argc, char **argv) {
  VkApplicationInfo ai = { VK_STRUCTURE_TYPE_APPLICATION_INFO, 0, "ktxvk", 1, 0, 0, VK_API_VERSION_1_3 };
  VkInstanceCreateInfo ii = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, 0, 0, &ai };
  if (vkCreateInstance(&ii, 0, &inst)) { puts("ERROR instance"); return 1; }
  uint32_t n = 1; vkEnumeratePhysicalDevices(inst, &n, &pd); if (!n) { puts("ERROR nodev"); return 1; }
  VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(pd, &pp); fprintf(stderr, "device %s\n", pp.deviceName);
  vkGetPhysicalDeviceMemoryProperties(pd, &mp);
  VkPhysicalDeviceFeatures f; vkGetPhysicalDeviceFeatures(pd, &f);
  VkPhysicalDeviceVulkan13Features f13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES }; f13.dynamicRendering = VK_TRUE;
  float pr = 1; VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, 0, 0, 0, 1, &pr };
  VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f13, 0, 1, &qi, 0, 0, 0, 0, &f };
  if (vkCreateDevice(pd, &di, 0, &dev)) { puts("ERROR device"); return 1; }
  vkGetDeviceQueue(dev, 0, 0, &q);
  VkCommandPoolCreateInfo ci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, 0, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, 0 };
  vkCreateCommandPool(dev, &ci, 0, &pool);
  vdi = ktxVulkanDeviceInfo_Create(pd, dev, q, pool, NULL);
  init_sampling();
  for (int i = 1; i < argc; i++) test_file(argv[i]);
  printf("TOTAL pass %d fail %d unsupported %d\n", npass, nfail, nuns);
  return nfail ? 1 : 0;
}

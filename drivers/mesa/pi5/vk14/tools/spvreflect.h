/* SPIR-V reflection shared by spvcomp and rtcache: descriptor bindings from the module's own
 * DescriptorSet/Binding decorations and variable types, and the entry point.
 */
#pragma once
#include "vkt.h"

struct var { uint32_t id, type_ptr, set, binding, has_set, has_binding; };

static uint32_t *spv_load(const char *path, size_t *n)
{
   FILE *f = fopen(path, "rb");
   if (!f) return NULL;
   fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
   uint32_t *w = malloc(sz); if (fread(w, 1, sz, f) != (size_t)sz) { fclose(f); free(w); return NULL; }
   fclose(f); *n = sz / 4; return w;
}

/* descriptor type of a pointee type id; count via *count */
static int desc_type(uint32_t *w, size_t n, uint32_t *def, uint32_t *block, uint32_t *bufblock,
                     uint32_t t, uint32_t sc, uint32_t *count)
{
   *count = 1;
   for (int guard = 0; guard < 8; guard++) {
      uint32_t *ins = w + def[t]; uint32_t op = ins[0] & 0xffff;
      if (op == 28) { /* OpTypeArray: length constant */
         uint32_t *c = w + def[ins[3]]; *count *= c[3]; t = ins[2]; continue; }
      if (op == 29) { *count *= 64; t = ins[2]; continue; } /* runtime array */
      if (op == 25) { /* OpTypeImage */
         uint32_t dim = ins[3], sampled = ins[7];
         if (dim == 5) return sampled == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
         if (dim == 6) return VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
         return sampled == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; }
      if (op == 26) return VK_DESCRIPTOR_TYPE_SAMPLER;
      if (op == 27) return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      if (op == 5341) return VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
      if (op == 30) { /* struct */
         if (sc == 12 || bufblock[t]) return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
         (void)block; return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; }
      return -1;
   }
   return -1;
}

struct spv_layout {
   VkDescriptorSetLayoutBinding b[8][64];
   int nb[8], nsets;
};

/* Adds the module's bindings to *l (a binding already present is kept); returns the execution
 * model (5 GLCompute, 5313.. ray tracing stages) and the entry point name, or -1 if unreadable.
 */
static int spv_reflect(uint32_t *w, size_t n, const char *name, struct spv_layout *l, char entry[256])
{
   uint32_t bound = w[3];
   uint32_t *def = calloc(bound, 4), *block = calloc(bound, 4), *bufblock = calloc(bound, 4);
   struct var *vars = calloc(bound, sizeof *vars); int nv = 0;
   uint32_t *setv = calloc(bound, 4), *bindv = calloc(bound, 4), *hs = calloc(bound, 4), *hb = calloc(bound, 4);
   snprintf(entry, 256, "main"); int model = -1;
   for (size_t i = 5; i < n;) {
      uint32_t op = w[i] & 0xffff, len = w[i] >> 16; if (!len) break;
      switch (op) {
      case 15: model = w[i + 1]; snprintf(entry, 256, "%s", (char *)&w[i + 3]); break;
      case 71: /* OpDecorate */
         if (w[i + 2] == 34) { setv[w[i + 1]] = w[i + 3]; hs[w[i + 1]] = 1; }
         if (w[i + 2] == 33) { bindv[w[i + 1]] = w[i + 3]; hb[w[i + 1]] = 1; }
         if (w[i + 2] == 2) block[w[i + 1]] = 1;
         if (w[i + 2] == 3) bufblock[w[i + 1]] = 1;
         break;
      case 59: vars[nv].id = w[i + 2]; vars[nv].type_ptr = w[i + 1]; nv++; /* fallthrough */
      default:
         /* result id position: types/constants have it at 1, most others at 2 */
         if ((op >= 19 && op <= 39) || op == 5341 || op == 4472) def[w[i + 1]] = i;
         else if (op == 43 || op == 44 || op == 59 || op == 50 || op == 51) def[w[i + 2]] = i;
         break;
      }
      i += len;
   }
   for (int v = 0; v < nv; v++) {
      uint32_t id = vars[v].id; if (!hs[id] || !hb[id]) continue;
      uint32_t *p = w + def[vars[v].type_ptr]; /* OpTypePointer: result, storage class, type */
      uint32_t count; int dt = desc_type(w, n, def, block, bufblock, p[3], p[2], &count);
      uint32_t s = setv[id]; if (dt < 0 || s >= 8 || l->nb[s] >= 64) { printf("SPVREFLECT %s: binding %u.%u type?\n", name, s, bindv[id]); continue; }
      int dup = 0;
      for (int k = 0; k < l->nb[s]; k++) dup |= l->b[s][k].binding == bindv[id];
      if (!dup)
         l->b[s][l->nb[s]++] = (VkDescriptorSetLayoutBinding){ .binding = bindv[id], .descriptorType = dt, .descriptorCount = count,
                                                               .stageFlags = VK_SHADER_STAGE_ALL };
      if (s + 1 > (uint32_t)l->nsets) l->nsets = s + 1;
   }
   free(def); free(block); free(bufblock); free(vars); free(setv); free(bindv); free(hs); free(hb);
   return model;
}

static VkPipelineLayout spv_pipeline_layout(struct vkt *t, const struct spv_layout *l)
{
   VkDescriptorSetLayout dsl[8];
   for (int s = 0; s < l->nsets; s++) {
      VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                              .bindingCount = l->nb[s], .pBindings = l->b[s] };
      VKR(t->vkCreateDescriptorSetLayout(t->dev, &lci, NULL, &dsl[s]));
   }
   VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_ALL, .size = 256 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = l->nsets,
                                       .pSetLayouts = dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout layout; VKR(t->vkCreatePipelineLayout(t->dev, &plci, NULL, &layout));
   return layout;
}

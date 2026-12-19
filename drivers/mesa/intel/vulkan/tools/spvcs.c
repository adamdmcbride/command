/* Compile a SPIR-V compute shader with a given descriptor layout (regression probe for driver
 * crashes found by other suites; no dispatch).
 *   spvcs ICD SPV_FILE LAYOUT [ENTRY]
 * LAYOUT: comma-separated set:binding:type:count[v][u]  (v = variable count, u = update-after-bind
 * and partially bound), type one of ubo ssbo img tex smp cis utb stb.  "-" for none.
 * Prints "END spvcs checks=1 fail=0" when vkCreateComputePipelines returns (any result). */
#include "vkt.h"
static VkDescriptorType type_of(const char *s)
{
   if (!strcmp(s, "ubo")) return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
   if (!strcmp(s, "ssbo")) return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   if (!strcmp(s, "img")) return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
   if (!strcmp(s, "tex")) return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
   if (!strcmp(s, "smp")) return VK_DESCRIPTOR_TYPE_SAMPLER;
   if (!strcmp(s, "cis")) return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   if (!strcmp(s, "utb")) return VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
   if (!strcmp(s, "stb")) return VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER;
   printf("bad type %s\n", s); exit(2);
}
int main(int argc, char **argv)
{
   if (argc < 4) { printf("usage: spvcs ICD SPV LAYOUT [ENTRY]\n"); return 2; }
   struct vkt t;
   char *nargv[3] = { argv[0], argv[1], "." };
   vkt_init(&t, 3, nargv, NULL, NULL, 0);
   FILE *f = fopen(argv[2], "rb");
   if (!f) { printf("open %s\n", argv[2]); return 2; }
   fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
   uint32_t *code = malloc(n); if (fread(code, 1, n, f) != (size_t)n) return 2; fclose(f);
   VkShaderModuleCreateInfo smci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n, .pCode = code };
   VkShaderModule mod; VKR(t.vkCreateShaderModule(t.dev, &smci, NULL, &mod));

   enum { MAXS = 8, MAXB = 16 };
   VkDescriptorSetLayoutBinding bd[MAXS][MAXB]; VkDescriptorBindingFlags bf[MAXS][MAXB];
   uint32_t nb[MAXS] = { 0 }, nsets = 0; int uab[MAXS] = { 0 };
   char *spec = strdup(argv[3]);
   for (char *tok = strtok(spec, ","); tok && strcmp(tok, "-"); tok = strtok(NULL, ",")) {
      unsigned s, bi, cnt; char ty[8], fl[8] = "";
      if (sscanf(tok, "%u:%u:%7[a-z]:%u%7s", &s, &bi, ty, &cnt, fl) < 4 || s >= MAXS) { printf("bad %s\n", tok); return 2; }
      VkDescriptorBindingFlags flags = 0;
      if (strchr(fl, 'v')) flags |= VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
      if (strchr(fl, 'u')) { flags |= VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT; uab[s] = 1; }
      bd[s][nb[s]] = (VkDescriptorSetLayoutBinding){ bi, type_of(ty), cnt, VK_SHADER_STAGE_ALL, NULL };
      bf[s][nb[s]++] = flags;
      if (s + 1 > nsets) nsets = s + 1;
   }
   VkDescriptorSetLayout dsl[MAXS];
   for (uint32_t s = 0; s < nsets; s++) {
      VkDescriptorSetLayoutBindingFlagsCreateInfo bfi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
         .bindingCount = nb[s], .pBindingFlags = bf[s] };
      VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &bfi,
         .flags = uab[s] ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT : 0, .bindingCount = nb[s], .pBindings = bd[s] };
      VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl[s]));
   }
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = nsets, .pSetLayouts = dsl };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = mod,
                 .pName = argc > 4 ? argv[4] : "main" } };
   VkPipeline cp;
   VkResult r = t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp);
   printf("vkCreateComputePipelines %d\n", r);
   return vkt_done(&t, "spvcs", 1);
}

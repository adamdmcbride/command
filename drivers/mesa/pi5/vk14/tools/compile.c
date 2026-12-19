/* Compile-only check: builds a compute pipeline for each named SPIR-V
 * (SPV_DIR/<name>.spv, 4 storage buffers + 128-byte push constants) and
 * reports the result per shader.   compile ICD SPV_DIR name...
 * Default names (no list): every shaders/c_*.comp.
 */
#include "vkt.h"
#include <dirent.h>
static int try_one(struct vkt *t, VkPipelineLayout l, const char *name)
{
   printf("TRY %s\n", name); fflush(stdout);
   char path[512]; snprintf(path, sizeof(path), "%s/%s.spv", t->spv_dir, name);
   FILE *f = fopen(path, "rb"); if (!f) { printf("COMPILE %s MISSING\n", name); return 1; }
   fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
   uint32_t *code = malloc(n); if (fread(code, 1, n, f) != (size_t)n) exit(2); fclose(f);
   VkShaderModuleCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n, .pCode = code };
   VkShaderModule m; VKR(t->vkCreateShaderModule(t->dev, &ci, NULL, &m)); free(code);
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = l,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main" } };
   VkPipeline p; VkResult r = t->vkCreateComputePipelines(t->dev, VK_NULL_HANDLE, 1, &cci, NULL, &p);
   if (r == VK_SUCCESS) printf("COMPILE %s OK\n", name); else printf("COMPILE %s FAILED %d\n", name, r);
   fflush(stdout);
   return r != VK_SUCCESS;
}
int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc < 3 ? 2 : 3, argv, NULL, NULL, 0);
   VkDescriptorSetLayoutBinding b[4];
   for (uint32_t i = 0; i < 4; i++)
      b[i] = (VkDescriptorSetLayoutBinding){ .binding = i, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_ALL };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 4, .pBindings = b };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_ALL, .size = 128 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout l; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &l));
   int bad = 0, n = 0;
   if (argc > 3) {
      for (int i = 3; i < argc; i++, n++) bad += try_one(&t, l, argv[i]);
   } else {
      DIR *d = opendir(t.spv_dir); struct dirent *e;
      while (d && (e = readdir(d))) {
         size_t len = strlen(e->d_name);
         if (strncmp(e->d_name, "c_", 2) || len < 9 || strcmp(e->d_name + len - 9, ".comp.spv")) continue;
         char name[256]; snprintf(name, sizeof(name), "%.*s", (int)(len - 4), e->d_name);
         bad += try_one(&t, l, name); n++;
      }
   }
   printf("END compile shaders=%d failed=%d\n", n, bad);
   return bad ? 1 : 0;
}

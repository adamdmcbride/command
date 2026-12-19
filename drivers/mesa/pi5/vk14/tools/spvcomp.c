/* Compile arbitrary compute SPIR-V through the driver and time each pipeline.
 * Descriptor set layouts are derived from the module's own DescriptorSet/Binding
 * decorations and variable types, so any game's compute shaders can be checked
 * for compile failures, compile time and size without the game.
 *   spvcomp ICD DIR [file.spv ...]   (files are relative to DIR; default: every
 *                                     *.comp.spv and *.query.spv in DIR)
 * Prints one SPVCOMP line per module: ms, rc. Nothing is dispatched.
 * Env: SPVCOMP_DIR overrides DIR. SPVCOMP_RT=1 enables ray query (and V3DV_RT=1).
 */
#include "vkt.h"
#include <dirent.h>
#include <time.h>

#include "spvreflect.h"

static int compile_one(struct vkt *t, const char *dir, const char *name, int rt)
{
   char path[1024]; snprintf(path, sizeof path, "%s/%s", dir, name);
   size_t n; uint32_t *w = spv_load(path, &n);
   if (!w || n < 5 || w[0] != 0x07230203) { printf("SPVCOMP %s unreadable\n", name); return 1; }
   struct spv_layout l = {0}; char entry[256];
   int model = spv_reflect(w, n, name, &l, entry);
   if (model != 5) { printf("SPVCOMP %s skipped (execution model %d)\n", name, model); return 0; }
   int nsets = l.nsets;
   VkPipelineLayout layout = spv_pipeline_layout(t, &l);
   VkShaderModuleCreateInfo smci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n * 4, .pCode = w };
   VkShaderModule sm; VKR(t->vkCreateShaderModule(t->dev, &smci, NULL, &sm));
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                 .module = sm, .pName = entry } };
   struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
   VkPipeline pipe; VkResult r = t->vkCreateComputePipelines(t->dev, VK_NULL_HANDLE, 1, &cci, NULL, &pipe);
   clock_gettime(CLOCK_MONOTONIC, &t1);
   double ms = (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
   printf("SPVCOMP %s rc=%d ms=%.0f words=%zu sets=%d%s\n", name, r, ms, n, nsets, rt ? " rt" : "");
   fprintf(stderr, "SPVCOMP %s rc=%d ms=%.0f\n", name, r, ms);
   fflush(stdout);
   return r != VK_SUCCESS;
}

int main(int argc, char **argv)
{
   struct vkt t;
   int rt = getenv("SPVCOMP_RT") && atoi(getenv("SPVCOMP_RT"));
   if (rt) setenv("V3DV_RT", "1", 0);
   VkPhysicalDeviceRayQueryFeaturesKHR rq = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, .rayQuery = VK_TRUE };
   VkPhysicalDeviceAccelerationStructureFeaturesKHR as = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
                                                           .pNext = &rq, .accelerationStructure = VK_TRUE };
   const char *ext[] = { "VK_KHR_acceleration_structure", "VK_KHR_deferred_host_operations", "VK_KHR_ray_query" };
   vkt_init(&t, argc < 3 ? argc : 3, argv, rt ? &as : NULL, rt ? ext : NULL, rt ? 3 : 0);
   const char *dir = getenv("SPVCOMP_DIR") ? getenv("SPVCOMP_DIR") : t.spv_dir;
   int checks = 0;
   if (argc > 3) {
      for (int i = 3; i < argc; i++) { checks++; VKT_CHECK(!compile_one(&t, dir, argv[i], rt), "%s failed", argv[i]); }
   } else {
      DIR *d = opendir(dir); struct dirent *e;
      while (d && (e = readdir(d))) {
         size_t l = strlen(e->d_name);
         if ((l > 9 && !strcmp(e->d_name + l - 9, ".comp.spv")) || (l > 10 && !strcmp(e->d_name + l - 10, ".query.spv"))) {
            checks++; VKT_CHECK(!compile_one(&t, dir, e->d_name, rt), "%s failed", e->d_name); }
      }
      if (d) closedir(d);
   }
   return vkt_done(&t, "spvcomp", checks);
}

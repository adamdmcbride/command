/* Ray-tracing pipeline creation through a VkPipelineCache, timed: builds one pipeline per
 * *.rgen.pipeline.spv in DIR, together with every miss, closest-hit, any-hit and intersection
 * module there (Q2RTX's layout: one miss group, an opaque hit group, one hit group per any-hit
 * shader, and a procedural group when there is an intersection shader). Each pipeline is created
 * twice with the same cache; the second must report a cache hit through creation feedback and
 * be fast. Prints one RTCACHE line per pipeline: first ms, second ms, hit.
 *   rtcache ICD DIR      (SPVCOMP_DIR overrides DIR)
 */
#include "spvreflect.h"
#include <dirent.h>
#include <time.h>

static PFN_vkCreateRayTracingPipelinesKHR CreateRTP;
static PFN_vkCreatePipelineCache CreateCache;

#define MAXM 32
struct mod { char name[256], entry[256]; int model; VkShaderModule sm; };

static double now_ms(void)
{
   struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
   return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static VkShaderStageFlagBits stage_of(int model)
{
   switch (model) {
   case 5313: return VK_SHADER_STAGE_RAYGEN_BIT_KHR;
   case 5314: return VK_SHADER_STAGE_INTERSECTION_BIT_KHR;
   case 5315: return VK_SHADER_STAGE_ANY_HIT_BIT_KHR;
   case 5316: return VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;
   case 5317: return VK_SHADER_STAGE_MISS_BIT_KHR;
   default: return 0;
   }
}

int main(int argc, char **argv)
{
   setenv("V3DV_RT", "1", 1);
   struct vkt t;
   VkPhysicalDeviceRayQueryFeaturesKHR rq = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, .rayQuery = VK_TRUE };
   VkPhysicalDeviceRayTracingPipelineFeaturesKHR rtf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR, .pNext = &rq, .rayTracingPipeline = VK_TRUE };
   VkPhysicalDeviceAccelerationStructureFeaturesKHR asf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, .pNext = &rtf, .accelerationStructure = VK_TRUE };
   const char *ext[] = { "VK_KHR_acceleration_structure", "VK_KHR_deferred_host_operations",
                         "VK_KHR_ray_tracing_pipeline", "VK_KHR_ray_query" };
   vkt_init(&t, argc < 3 ? argc : 3, argv, &asf, ext, 4);
   int checks = 0;
   CreateRTP = (PFN_vkCreateRayTracingPipelinesKHR)t.gipa(t.inst, "vkCreateRayTracingPipelinesKHR");
   CreateCache = (PFN_vkCreatePipelineCache)t.gipa(t.inst, "vkCreatePipelineCache");
   checks++; VKT_CHECK(CreateRTP && CreateCache, "entry points");
   if (!CreateRTP || !CreateCache) return vkt_done(&t, "rtcache", checks);
   const char *dir = getenv("SPVCOMP_DIR") ? getenv("SPVCOMP_DIR") : t.spv_dir;

   /* every *.pipeline.spv module; one shared layout from all of them */
   struct mod m[MAXM]; int nm = 0;
   struct spv_layout l = {0};
   DIR *d = opendir(dir); struct dirent *e;
   while (d && (e = readdir(d)) && nm < MAXM) {
      size_t len = strlen(e->d_name);
      if (len < 13 || strcmp(e->d_name + len - 13, ".pipeline.spv")) continue;
      char path[1024]; snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
      size_t n; uint32_t *w = spv_load(path, &n);
      if (!w || n < 5 || w[0] != 0x07230203) continue;
      struct mod *x = &m[nm];
      snprintf(x->name, sizeof x->name, "%s", e->d_name);
      x->model = spv_reflect(w, n, e->d_name, &l, x->entry);
      if (!stage_of(x->model)) { free(w); continue; }
      VkShaderModuleCreateInfo smci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n * 4, .pCode = w };
      VKR(t.vkCreateShaderModule(t.dev, &smci, NULL, &x->sm));
      free(w);
      nm++;
   }
   if (d) closedir(d);
   VkPipelineLayout layout = spv_pipeline_layout(&t, &l);

   int miss = -1, chit = -1, isec = -1;
   for (int i = 0; i < nm; i++) {
      if (m[i].model == 5317 && miss < 0) miss = i;
      if (m[i].model == 5316 && chit < 0) chit = i;
      if (m[i].model == 5314 && isec < 0) isec = i;
   }
   checks++; VKT_CHECK(miss >= 0 && chit >= 0, "no miss or closest-hit module in %s", dir);

   for (int r = 0; r < nm && miss >= 0 && chit >= 0; r++) {
      if (m[r].model != 5313) continue;
      /* stages: rgen, miss, chit, any-hits, isec */
      VkPipelineShaderStageCreateInfo st[MAXM]; int ns = 0, idx[MAXM];
      for (int i = 0; i < nm; i++) {
         if (m[i].model == 5313 && i != r) continue;
         idx[i] = ns;
         st[ns++] = (VkPipelineShaderStageCreateInfo){ .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = stage_of(m[i].model), .module = m[i].sm, .pName = m[i].entry };
      }
      VkRayTracingShaderGroupCreateInfoKHR g[MAXM]; int ng = 0;
      const VkRayTracingShaderGroupCreateInfoKHR none = { .sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
         .generalShader = VK_SHADER_UNUSED_KHR, .closestHitShader = VK_SHADER_UNUSED_KHR,
         .anyHitShader = VK_SHADER_UNUSED_KHR, .intersectionShader = VK_SHADER_UNUSED_KHR };
      g[ng] = none; g[ng].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR; g[ng++].generalShader = idx[r];
      g[ng] = none; g[ng].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR; g[ng++].generalShader = idx[miss];
      g[ng] = none; g[ng].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR; g[ng++].closestHitShader = idx[chit];
      for (int i = 0; i < nm; i++) {
         if (m[i].model != 5315) continue;
         g[ng] = none; g[ng].closestHitShader = idx[chit]; g[ng].anyHitShader = idx[i];
         if (isec >= 0 && strstr(m[i].name, "beam")) {
            g[ng].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR; g[ng].intersectionShader = idx[isec];
         } else {
            g[ng].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;
         }
         ng++;
      }
      VkPipelineCacheCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
      VkPipelineCache cache; VKR(CreateCache(t.dev, &cci, NULL, &cache));
      double ms[2]; uint32_t fb_flags[2]; VkResult rc[2];
      for (int pass = 0; pass < 2; pass++) {
         VkPipelineCreationFeedback fb = {0};
         VkPipelineCreationFeedbackCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO,
            .pPipelineCreationFeedback = &fb };
         VkRayTracingPipelineCreateInfoKHR info = { .sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR,
            .pNext = &fci, .stageCount = ns, .pStages = st, .groupCount = ng, .pGroups = g,
            .maxPipelineRayRecursionDepth = 1, .layout = layout };
         VkPipeline p = VK_NULL_HANDLE;
         double t0 = now_ms();
         rc[pass] = CreateRTP(t.dev, VK_NULL_HANDLE, cache, 1, &info, NULL, &p);
         ms[pass] = now_ms() - t0;
         fb_flags[pass] = fb.flags;
         if (p) t.vkDestroyPipeline(t.dev, p, NULL);
      }
      const int hit = !!(fb_flags[1] & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT);
      printf("RTCACHE %s stages=%d groups=%d rc=%d,%d first_ms=%.0f second_ms=%.0f hit=%d\n",
             m[r].name, ns, ng, rc[0], rc[1], ms[0], ms[1], hit);
      fprintf(stderr, "RTCACHE %s first %.0f second %.0f hit %d\n", m[r].name, ms[0], ms[1], hit);
      fflush(stdout);
      checks++; VKT_CHECK(rc[0] == VK_SUCCESS && rc[1] == VK_SUCCESS, "%s: create failed %d %d", m[r].name, rc[0], rc[1]);
      checks++; VKT_CHECK(hit, "%s: second create was not a cache hit", m[r].name);
      if (getenv("RTCACHE_FAST")) {
         checks++; VKT_CHECK(ms[1] * 10 < ms[0], "%s: cached create %.0f ms vs %.0f ms", m[r].name, ms[1], ms[0]);
      }
   }
   return vkt_done(&t, "rtcache", checks);
}

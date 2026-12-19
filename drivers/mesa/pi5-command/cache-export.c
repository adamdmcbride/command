/* Compile cache.comp with glslangValidator -V --vn shader -o shader.h cache.comp.
 * Run with a single selected V3DV ICD and the disk shader cache disabled.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

#define CHECK(x) do { VkResult r = (x); if (r != VK_SUCCESS) { \
   fprintf(stderr, "%s returned %d\n", #x, r); exit(2); } } while (0)
#define REQUIRE(x) do { if (!(x)) { fprintf(stderr, "check at line %d failed: %s\n", __LINE__, #x); exit(3); } } while (0)

static VkPipelineCache
load_cache(VkDevice device, const void *bytes, size_t length)
{
   VkPipelineCacheCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
      .initialDataSize = length, .pInitialData = length ? bytes : NULL
   };
   VkPipelineCache cache;
   CHECK(vkCreatePipelineCache(device, &info, NULL, &cache));
   return cache;
}

#include "shader.h"

int main(int argc, char **argv)
{
   REQUIRE(argc == 1 || argc == 3);
   VkApplicationInfo app = {.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion=VK_API_VERSION_1_1};
   VkInstanceCreateInfo ci = {.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo=&app};
   VkInstance instance;
   CHECK(vkCreateInstance(&ci, NULL, &instance));
   uint32_t n = 1;
   VkPhysicalDevice physical;
   CHECK(vkEnumeratePhysicalDevices(instance, &n, &physical));
   REQUIRE(n == 1);
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(physical, &props);
   REQUIRE(strstr(props.deviceName, "V3D") != NULL);
   float priority = 1;
   VkDeviceQueueCreateInfo queue = {.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=0,.queueCount=1,.pQueuePriorities=&priority};
   VkDeviceCreateInfo dev_info = {.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&queue};
   VkDevice dev;
   CHECK(vkCreateDevice(physical,&dev_info,NULL,&dev));
   printf("%s textures=%u uuid=", props.deviceName, props.limits.maxPerStageDescriptorSampledImages);
   for (unsigned i = 0; i < VK_UUID_SIZE; ++i)
      printf("%02x", props.pipelineCacheUUID[i]);
   puts("");

   VkPipelineCache original = load_cache(dev, NULL, 0);
   VkShaderModuleCreateInfo module_info = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = sizeof(shader), .pCode = shader
   };
   VkShaderModule module;
   CHECK(vkCreateShaderModule(dev, &module_info, NULL, &module));
   VkPipelineLayoutCreateInfo layout_info = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
   };
   VkPipelineLayout layout;
   CHECK(vkCreatePipelineLayout(dev, &layout_info, NULL, &layout));
   VkComputePipelineCreateInfo compute = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .layout = layout,
      .stage = {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"
      }
   };
   VkPipeline pipeline;
   CHECK(vkCreateComputePipelines(dev, original, 1, &compute, NULL, &pipeline));
   vkDestroyPipeline(dev, pipeline, NULL);
   vkDestroyPipelineLayout(dev, layout, NULL);
   vkDestroyShaderModule(dev, module, NULL);

   size_t full_size = 0;
   CHECK(vkGetPipelineCacheData(dev, original, &full_size, NULL));

   const size_t header = sizeof(VkPipelineCacheHeaderVersionOne);
   REQUIRE(full_size > 2 * (header + 8));
   size_t failures = 0, different = 0;
   uint8_t *first = malloc(full_size + 1), *second = malloc(full_size + 1);
   REQUIRE(first && second);
   for (size_t budget = 0; budget <= full_size; ++budget) {
      size_t a = budget, b = budget;
      memset(first, 0, budget + 1);
      memset(second, 0xd6, budget + 1);
      VkResult one = vkGetPipelineCacheData(dev, original, &a, first);
      VkResult two = vkGetPipelineCacheData(dev, original, &b, second);
      REQUIRE(a <= budget && b <= budget);
      REQUIRE(first[budget] == 0 && second[budget] == 0xd6);
      int equal = one == two && a == b && !memcmp(first, second, a);
      VkResult expected = budget == full_size ? VK_SUCCESS : VK_INCOMPLETE;
      int valid = equal && one == expected && (budget < header ? a == 0 : a >= header);
      if (budget == full_size)
         valid = valid && a == full_size;
      if (valid && a) {
         VkPipelineCache copy = load_cache(dev, first, a);
         size_t imported = 0;
         CHECK(vkGetPipelineCacheData(dev, copy, &imported, NULL));
         valid = imported == (a == header ? header + 8 : a);
         vkDestroyPipelineCache(dev, copy, NULL);
      }
      if (budget == header || budget == header + 4 || budget == full_size - 1 ||
          budget == full_size || (!valid && !failures))
         printf("request=%zu returned=%zu identical=%d valid=%d\n", budget, a, equal, valid);
      failures += !valid;
      different += !equal;
   }
   if (argc == 3) {
      /* A second process can check a complete export from the other build. */
      FILE *file = fopen(argv[2], "rb");
      if (file) {
         REQUIRE(fread(second, 1, full_size + 1, file) == full_size && feof(file));
         fclose(file);
         VkPipelineCache foreign = load_cache(dev, second, full_size);
         size_t imported = 0;
         CHECK(vkGetPipelineCacheData(dev, foreign, &imported, NULL));
         vkDestroyPipelineCache(dev, foreign, NULL);
         REQUIRE(imported == header + 8);
         printf("foreign cache ignored, empty size=%zu\n", imported);
      } else {
         REQUIRE(!strcmp(argv[2], "-"));
      }
      file = fopen(argv[1], "wb");
      REQUIRE(file && fwrite(first, 1, full_size, file) == full_size);
      REQUIRE(fclose(file) == 0);
   }
   free(first);
   free(second);
   vkDestroyPipelineCache(dev, original, NULL);
   vkDestroyDevice(dev,NULL);
   vkDestroyInstance(instance,NULL);

   printf("cases=%zu failures=%zu different=%zu\n", full_size + 1, failures, different);
   return failures != 0;
}

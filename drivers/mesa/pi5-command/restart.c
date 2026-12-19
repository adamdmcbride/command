// V3DV compute restart probe. Run in a fresh directory per ICD.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "restart.h"

#define REQUIRE(x) do { if (!(x)) { fprintf(stderr, "failed: %s\n", #x); exit(2); } } while (0)
#define VK(x) do { VkResult r = (x); if (r) { fprintf(stderr, "%s returned %d\n", #x, r); exit(3); } } while (0)
enum { N = 4096, bytes = N * sizeof(uint32_t) };

static void save(const char *name, const void *data, size_t size)
{
   FILE *f = fopen(name, "wbx");
   REQUIRE(f && fwrite(data, 1, size, f) == size && fclose(f) == 0);
}

static void export_cache(VkDevice d, VkPipelineCache cache, int partial)
{
   size_t size = 0;
   VK(vkGetPipelineCacheData(d, cache, &size, NULL));
   REQUIRE(size > 40);
   size_t capacity = size - partial;
   void *data = calloc(1, capacity);
   REQUIRE(data);
   size_t written = capacity;
   VkResult result = vkGetPipelineCacheData(d, cache, &written, data);
   REQUIRE(result == (partial ? VK_INCOMPLETE : VK_SUCCESS));
   REQUIRE(partial ? written >= 40 && written < capacity : written == capacity);
   save(partial ? "partial.bin" : "full.bin", data, written);
   printf("capacity=%zu written=%zu\n", capacity, written);
   free(data);
}

static uint32_t seed(uint32_t i) { return i * 1234567u + 0xdeadbeefu; }

int main(int argc, char **argv)
{
   REQUIRE(argc == 2);
   int cold = !strcmp(argv[1], "cold"), warm = !strcmp(argv[1], "warm");
   REQUIRE(cold || warm || !strcmp(argv[1], "partial"));
   VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3};
   VkInstanceCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
   VkInstance instance;
   VK(vkCreateInstance(&ci, NULL, &instance));
   uint32_t n = 1;
   VkPhysicalDevice gpu;
   VK(vkEnumeratePhysicalDevices(instance, &n, &gpu));
   REQUIRE(n == 1);
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(gpu, &props);
   REQUIRE(strstr(props.deviceName, "V3D"));
   printf("%s %s uuid=", argv[1], props.deviceName);
   for (unsigned i = 0; i < VK_UUID_SIZE; ++i) printf("%02x", props.pipelineCacheUUID[i]);
   puts("");
   float priority = 1;
   VkDeviceQueueCreateInfo queue = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueCount = 1, .pQueuePriorities = &priority};
   VkPhysicalDeviceVulkan13Features features = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
      .pipelineCreationCacheControl = VK_TRUE};
   VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &features,
      .queueCreateInfoCount = 1, .pQueueCreateInfos = &queue};
   VkDevice d;
   VK(vkCreateDevice(gpu, &di, NULL, &d));
   VkQueue q;
   vkGetDeviceQueue(d, 0, 0, &q);

   VkPipelineCacheCreateInfo info = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
   void *input = NULL;
   if (!cold) {
      FILE *f = fopen(warm ? "full.bin" : "partial.bin", "rb");
      REQUIRE(f && !fseek(f, 0, SEEK_END));
      long length = ftell(f);
      REQUIRE(length > 40 && length < 1048576 && !fseek(f, 0, SEEK_SET));
      input = malloc(length);
      REQUIRE(input && fread(input, length, 1, f) == 1 && !fclose(f));
      info.initialDataSize = length;
      info.pInitialData = input;
   }
   VkPipelineCache cache;
   VK(vkCreatePipelineCache(d, &info, NULL, &cache));
   free(input);
   size_t imported = 0;
   VK(vkGetPipelineCacheData(d, cache, &imported, NULL));
   printf("imported=%zu\n", imported);
   REQUIRE(imported == (cold ? 40 : info.initialDataSize));

   VkDescriptorSetLayoutBinding binding = {.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
      .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
   VkDescriptorSetLayoutCreateInfo sli = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 1, .pBindings = &binding};
   VkDescriptorSetLayout set_layout;
   VK(vkCreateDescriptorSetLayout(d, &sli, NULL, &set_layout));
   VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1, .pSetLayouts = &set_layout};
   VkPipelineLayout layout;
   VK(vkCreatePipelineLayout(d, &li, NULL, &layout));
   VkShaderModuleCreateInfo sm = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = sizeof(shader), .pCode = shader};
   VkShaderModule module;
   VK(vkCreateShaderModule(d, &sm, NULL, &module));
   VkPipelineCreationFeedback feedback = {0};
   VkPipelineCreationFeedbackCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO,
      .pPipelineCreationFeedback = &feedback};
   VkComputePipelineCreateInfo compute = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .pNext = &fi, .flags = warm ? VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT : 0,
      .layout = layout, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"}};
   VkPipeline pipeline;
   VK(vkCreateComputePipelines(d, cache, 1, &compute, NULL, &pipeline));
   printf("feedback=%u compile_forbidden=%d\n", feedback.flags, warm);
   REQUIRE(feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT);
   REQUIRE(!!(feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT) == warm);
   if (cold) {
      export_cache(d, cache, 0);
      if (getenv("TEST_PARTIAL")) export_cache(d, cache, 1);
   }

   VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = bytes, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
   VkBuffer buffer;
   VK(vkCreateBuffer(d, &bi, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(d, buffer, &req);
   VkPhysicalDeviceMemoryProperties mem;
   vkGetPhysicalDeviceMemoryProperties(gpu, &mem);
   VkMemoryPropertyFlags flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
   uint32_t type = 0;
   while (type < mem.memoryTypeCount && (!(req.memoryTypeBits & (1u << type)) ||
          (mem.memoryTypes[type].propertyFlags & flags) != flags)) type++;
   REQUIRE(type < mem.memoryTypeCount);
   VkMemoryAllocateInfo ma = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = req.size, .memoryTypeIndex = type};
   VkDeviceMemory memory;
   VK(vkAllocateMemory(d, &ma, NULL, &memory));
   VK(vkBindBufferMemory(d, buffer, memory, 0));
   void *mapped;
   VK(vkMapMemory(d, memory, 0, bytes, 0, &mapped));
   uint32_t *words = mapped;
   for (uint32_t i = 0; i < N; i++) words[i] = seed(i);

   VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
   VkDescriptorPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &ps};
   VkDescriptorPool pool;
   VK(vkCreateDescriptorPool(d, &pi, NULL, &pool));
   VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
   VkDescriptorSet set;
   VK(vkAllocateDescriptorSets(d, &ai, &set));
   VkDescriptorBufferInfo db = {buffer, 0, bytes};
   VkWriteDescriptorSet write = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .dstSet = set, .descriptorCount = 1, .descriptorType = ps.type, .pBufferInfo = &db};
   vkUpdateDescriptorSets(d, 1, &write, 0, NULL);
   VkCommandPoolCreateInfo pc = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   VK(vkCreateCommandPool(d, &pc, NULL, &commands));
   VkCommandBufferAllocateInfo ca = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = commands, .commandBufferCount = 1};
   VkCommandBuffer cmd;
   VK(vkAllocateCommandBuffers(d, &ca, &cmd));
   VkCommandBufferBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   VK(vkBeginCommandBuffer(cmd, &begin));
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, NULL);
   vkCmdDispatch(cmd, N / 64, 1, 1);
   VkMemoryBarrier barrier = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                        0, 1, &barrier, 0, NULL, 0, NULL);
   VK(vkEndCommandBuffer(cmd));
   VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 1, .pCommandBuffers = &cmd};
   VK(vkQueueSubmit(q, 1, &submit, VK_NULL_HANDLE));
   VK(vkQueueWaitIdle(q));
   save(cold ? "cold.out" : warm ? "warm.out" : "partial.out", words, bytes);
   for (uint32_t i = 0; i < N; i++) {
      uint32_t x = seed(i) ^ (i * 2654435769u);
      uint32_t expected = (x ^ (x >> 16)) * 2246822519u + 17u;
      if (words[i] != expected) {
         fprintf(stderr, "first mismatch i=%u actual=%u expected=%u\n", i, words[i], expected);
         return 4;
      }
   }
   vkUnmapMemory(d, memory);
   vkDestroyCommandPool(d, commands, NULL);
   vkDestroyDescriptorPool(d, pool, NULL);
   vkDestroyBuffer(d, buffer, NULL);
   vkFreeMemory(d, memory, NULL);
   vkDestroyPipeline(d, pipeline, NULL);
   vkDestroyShaderModule(d, module, NULL);
   vkDestroyPipelineLayout(d, layout, NULL);
   vkDestroyDescriptorSetLayout(d, set_layout, NULL);
   vkDestroyPipelineCache(d, cache, NULL);
   vkDestroyDevice(d, NULL);
   vkDestroyInstance(instance, NULL);
   printf("verified=%d\n", N);
   return 0;
}

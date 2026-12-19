/* Reuse the exact same memory/device/shader helpers as the other physical
 * probe. */
#define main graphics_probe_entry
#include "check-driver.c"
#undef main
int main(int argc, char **argv) {
  if (argc != 2)
    return 2;
  setvbuf(stdout, NULL, _IONBF, 0);
  VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                           .apiVersion = VK_API_VERSION_1_2};
  VkInstanceCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                             .pApplicationInfo = &app};
  VkInstance instance;
  VK(vkCreateInstance(&ii, 0, &instance));
  uint32_t n = 1;
  VkPhysicalDevice gpu;
  VK(vkEnumeratePhysicalDevices(instance, &n, &gpu));
  if (n != 1)
    return 2;
  VkPhysicalDeviceProperties pr;
  vkGetPhysicalDeviceProperties(gpu, &pr);
  if (strncmp(pr.deviceName, "V3D", 3))
    return 2;
  VkPhysicalDeviceFeatures f;
  vkGetPhysicalDeviceFeatures(gpu, &f);
  if (!f.shaderUniformBufferArrayDynamicIndexing) {
    printf("SKIP feature=shaderUniformBufferArrayDynamicIndexing\n");
    vkDestroyInstance(instance, 0);
    return 77;
  }
  vkGetPhysicalDeviceMemoryProperties(gpu, &types);
  uint32_t nq = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(gpu, &nq, NULL);
  VkQueueFamilyProperties *qs = calloc(nq, sizeof(*qs));
  vkGetPhysicalDeviceQueueFamilyProperties(gpu, &nq, qs);
  uint32_t family = 0;
  while (family < nq && !(qs[family].queueFlags & VK_QUEUE_COMPUTE_BIT))
    family++;
  free(qs);
  if (family == nq)
    return 2;
  float pri = 1;
  VkDeviceQueueCreateInfo qi = {.sType =
                                    VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                .queueFamilyIndex = family,
                                .queueCount = 1,
                                .pQueuePriorities = &pri};
  VkPhysicalDeviceFeatures enable = {.shaderUniformBufferArrayDynamicIndexing =
                                         1};
  VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                           .queueCreateInfoCount = 1,
                           .pQueueCreateInfos = &qi,
                           .pEnabledFeatures = &enable};
  VK(vkCreateDevice(gpu, &di, 0, &dev));
  VkQueue q;
  vkGetDeviceQueue(dev, family, 0, &q);
  uint32_t *data[3];
  const uint32_t sentinel[2] = {0x12341234, 0xdef0def0};
  VkDescriptorBufferInfo bi[3] = {{0}};
  for (int i = 0; i < 3; i++) {
    size_t size = i == 2 ? 64 : 16;
    bi[i].buffer = host_buffer(size,
                               (i == 2 ? VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
                                       : VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT),
                               (void **)&data[i]);
    bi[i].range = size;
    if (i < 2)
      *data[i] = sentinel[i];
  }
  VkDescriptorSetLayoutBinding b[2] = {
      {.binding = 0,
       .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
       .descriptorCount = 2,
       .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
      {.binding = 1,
       .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
       .descriptorCount = 1,
       .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT}};
  VkDescriptorSetLayoutCreateInfo sli = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 2,
      .pBindings = b};
  VkDescriptorSetLayout sl;
  VK(vkCreateDescriptorSetLayout(dev, &sli, 0, &sl));
  VkDescriptorPoolSize sz[2] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2},
                                {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}};
  VkDescriptorPoolCreateInfo dpi = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1,
      .poolSizeCount = 2,
      .pPoolSizes = sz};
  VkDescriptorPool dp;
  VK(vkCreateDescriptorPool(dev, &dpi, 0, &dp));
  VkDescriptorSetAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = dp,
      .descriptorSetCount = 1,
      .pSetLayouts = &sl};
  VkDescriptorSet ds;
  VK(vkAllocateDescriptorSets(dev, &ai, &ds));
  for (int i = 0; i < 2; i++) {
    VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                              .dstSet = ds,
                              .dstBinding = i,
                              .descriptorCount = i ? 1 : 2,
                              .descriptorType = b[i].descriptorType,
                              .pBufferInfo = i ? bi + 2 : bi};
    vkUpdateDescriptorSets(dev, 1, &w, 0, 0);
  }
  VkPushConstantRange prange = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 4};
  VkPipelineLayoutCreateInfo pli = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &sl,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &prange};
  VkPipelineLayout pl;
  VK(vkCreatePipelineLayout(dev, &pli, 0, &pl));
  VkShaderModule module = load_shader(argv[1]);
  VkComputePipelineCreateInfo cpi = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .layout = pl,
      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                .module = module,
                .pName = "main"}};
  VkPipeline pipe;
  VK(vkCreateComputePipelines(dev, 0, 1, &cpi, 0, &pipe));
  VkCommandPoolCreateInfo ci = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .queueFamilyIndex = family,
      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT};
  VkCommandPool pool;
  VK(vkCreateCommandPool(dev, &ci, 0, &pool));
  VkCommandBufferAllocateInfo cai = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = pool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1};
  VkCommandBuffer cb;
  VK(vkAllocateCommandBuffers(dev, &cai, &cb));
  int bad = 0;
  for (uint32_t flip = 0; flip < 2; flip++) {
    memset(data[2], 0xa5, 64);
    VK(vkResetCommandBuffer(cb, 0));
    VkCommandBufferBeginInfo beg = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(vkBeginCommandBuffer(cb, &beg));
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds,
                            0, 0);
    vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &flip);
    vkCmdDispatch(cb, 4, 1, 1);
    VkMemoryBarrier host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                            .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                            .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, NULL, 0,
                         NULL);
    VK(vkEndCommandBuffer(cb));
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                       .commandBufferCount = 1,
                       .pCommandBuffers = &cb};
    VK(vkQueueSubmit(q, 1, &si, 0));
    VK(vkQueueWaitIdle(q));
    for (int i = 0; i < 16; i++) {
      uint32_t want = sentinel[((i / 4) ^ flip) & 1];
      if (data[2][i] != want) {
        if (!bad)
          printf("FIRST_MISMATCH flip=%u lane=%d got=%08x expected=%08x\n",
                 flip, i, data[2][i], want);
        bad++;
      }
    }
  }
  vkDestroyCommandPool(dev, pool, 0);
  vkDestroyPipeline(dev, pipe, 0);
  vkDestroyShaderModule(dev, module, 0);
  vkDestroyPipelineLayout(dev, pl, 0);
  vkDestroyDescriptorPool(dev, dp, 0);
  vkDestroyDescriptorSetLayout(dev, sl, 0);
  for (uint32_t i = 0; i < nbuf; i++)
    vkDestroyBuffer(dev, buffers[i], 0);
  for (uint32_t i = 0; i < nmem; i++)
    vkFreeMemory(dev, memories[i], 0);
  vkDestroyDevice(dev, 0);
  vkDestroyInstance(instance, 0);
  printf("RESOURCE_INDEX_%s shader=%s words=32 mismatches=%d\n",
         bad ? "FAIL" : "PASS", argv[1], bad);
  return !!bad;
}

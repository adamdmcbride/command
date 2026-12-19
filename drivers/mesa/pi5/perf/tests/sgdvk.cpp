// sgdvk: runs sgdvk.spv with local size L (spec constant 0) over N groups and checks lid, gid and per-group count.
//   sgdvk SPV L N     prints SGDVK L=.. bad_lid=.. bad_gid=.. bad_count=.. first bad entries
#include <vulkan/vulkan.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>
#define CK(x) do { VkResult r_ = (x); if (r_) { fprintf(stderr, "%s = %d\n", #x, r_); exit(1); } } while (0)
int main(int argc, char **argv) {
  std::ifstream f(argv[1], std::ios::binary); std::vector<char> spv((std::istreambuf_iterator<char>(f)), {});
  uint32_t L = atoi(argv[2]), N = atoi(argv[3]), items = L * N;
  VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO}; ai.apiVersion = VK_API_VERSION_1_3;
  VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ici.pApplicationInfo = &ai; VkInstance inst; CK(vkCreateInstance(&ici, 0, &inst));
  uint32_t n = 1; VkPhysicalDevice pd; vkEnumeratePhysicalDevices(inst, &n, &pd);
  float pr = 1; VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; q.queueCount = 1; q.pQueuePriorities = &pr;
  VkPhysicalDeviceZeroInitializeWorkgroupMemoryFeatures zi{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ZERO_INITIALIZE_WORKGROUP_MEMORY_FEATURES}; zi.shaderZeroInitializeWorkgroupMemory = VK_TRUE;
  VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; if (getenv("ZI")) dci.pNext = &zi; dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &q; VkDevice d; CK(vkCreateDevice(pd, &dci, 0, &d));
  VkQueue qu; vkGetDeviceQueue(d, 0, 0, &qu);
  VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bc.size = items * 12; bc.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT; VkBuffer b; CK(vkCreateBuffer(d, &bc, 0, &b));
  VkMemoryRequirements mr; vkGetBufferMemoryRequirements(d, b, &mr); VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd, &mp);
  uint32_t ti = 0; while (!((mr.memoryTypeBits >> ti) & 1) || !(mp.memoryTypes[ti].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ti++;
  VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ma.allocationSize = mr.size; ma.memoryTypeIndex = ti; VkDeviceMemory m; CK(vkAllocateMemory(d, &ma, 0, &m)); vkBindBufferMemory(d, b, m, 0);
  uint32_t *o; vkMapMemory(d, m, 0, VK_WHOLE_SIZE, 0, (void **)&o); memset(o, 0xff, items * 12);
  VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; sm.codeSize = spv.size(); sm.pCode = (uint32_t *)spv.data(); VkShaderModule s; CK(vkCreateShaderModule(d, &sm, 0, &s));
  VkDescriptorSetLayoutBinding lb{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT};
  VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; dl.bindingCount = 1; dl.pBindings = &lb; VkDescriptorSetLayout sl; CK(vkCreateDescriptorSetLayout(d, &dl, 0, &sl));
  VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pl.setLayoutCount = 1; pl.pSetLayouts = &sl; VkPipelineLayout lay; CK(vkCreatePipelineLayout(d, &pl, 0, &lay));
  VkSpecializationMapEntry me{0, 0, 4}; VkSpecializationInfo si{1, &me, 4, &L};
  VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; cp.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_COMPUTE_BIT, s, "main", &si}; cp.layout = lay;
  VkPipeline pipe; CK(vkCreateComputePipelines(d, 0, 1, &cp, 0, &pipe));
  VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}; VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dp.maxSets = 1; dp.poolSizeCount = 1; dp.pPoolSizes = &ps; VkDescriptorPool pool; CK(vkCreateDescriptorPool(d, &dp, 0, &pool));
  VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; da.descriptorPool = pool; da.descriptorSetCount = 1; da.pSetLayouts = &sl; VkDescriptorSet ds; CK(vkAllocateDescriptorSets(d, &da, &ds));
  VkDescriptorBufferInfo bi{b, 0, VK_WHOLE_SIZE}; VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w.dstSet = ds; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w.pBufferInfo = &bi; vkUpdateDescriptorSets(d, 1, &w, 0, 0);
  VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; VkCommandPool cpool; CK(vkCreateCommandPool(d, &cpi, 0, &cpool));
  VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ca.commandPool = cpool; ca.commandBufferCount = 1; VkCommandBuffer cb; CK(vkAllocateCommandBuffers(d, &ca, &cb));
  VkCommandBufferBeginInfo bb{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; vkBeginCommandBuffer(cb, &bb);
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe); vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, lay, 0, 1, &ds, 0, 0); vkCmdDispatch(cb, N, 1, 1); vkEndCommandBuffer(cb);
  VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO}; sub.commandBufferCount = 1; sub.pCommandBuffers = &cb; CK(vkQueueSubmit(qu, 1, &sub, 0)); CK(vkQueueWaitIdle(qu));
  int bl = 0, bg = 0, bcn = 0; for (uint32_t i = 0; i < items; i++) { bl += o[3 * i] != i % L; bg += o[3 * i + 1] != i / L; bcn += o[3 * i + 2] != L; }
  printf("SGDVK L=%u N=%u bad_lid=%d bad_gid=%d bad_count=%d |", L, N, bl, bg, bcn);
  for (uint32_t i = 0, k = 0; i < items && k < 6; i++) if (o[3 * i] != i % L || o[3 * i + 1] != i / L || o[3 * i + 2] != L) { printf(" %u:%u,%u,%u", i, o[3 * i], o[3 * i + 1], o[3 * i + 2]); k++; }
  printf("\n"); return 0;
}

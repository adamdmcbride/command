// SPDX-License-Identifier: MIT
#include <vulkan/vulkan.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

int readback(VkPhysicalDevice, VkDevice, VkPipeline, VkPipelineLayout, VkDescriptorSetLayout, bool, bool, bool, bool);
#define CHECK(call) do { VkResult r = (call); if (r != VK_SUCCESS) { \
   std::fprintf(stderr, "%s failed (%d)\n", #call, int(r)); return 1; } } while (0)
int main(int argc,char**argv){
   if(argc!=3){
      std::fprintf(stderr,"usage: device-query-probe probe.spv vendor:device\n");
      return 2;
   }
   std::ifstream file(argv[1],std::ios::binary|std::ios::ate);
   auto length=file.tellg();
   if (!file || length < 20 || length > 1024 * 1024 || length % 4) return 2;
   std::vector<uint32_t> data(size_t(length) / 4);
   if (!file.seekg(0).read(reinterpret_cast<char *>(data.data()), length)) return 2;
   VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
   app.apiVersion = VK_API_VERSION_1_2;
   VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
   ci.pApplicationInfo = &app;
   VkInstance instance;
   CHECK(vkCreateInstance(&ci, nullptr, &instance));
   uint32_t count = 1;
   VkPhysicalDevice gpu;
   CHECK(vkEnumeratePhysicalDevices(instance, &count, &gpu));
   if (count != 1) return 2;
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(gpu, &props);
   std::printf("Compiler target %s\n", props.deviceName);
   char id[32];std::snprintf(id,sizeof(id),"%04x:%04x",props.vendorID,props.deviceID);
   std::printf("target=%s\n",id);
   if(std::strcmp(argv[2],id)||props.apiVersion<VK_API_VERSION_1_2||
      (props.deviceType!=VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU&&props.deviceType!=VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU))return 2;
   uint32_t n = 0;
   CHECK(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n, nullptr));
   std::vector<VkExtensionProperties> ext(n);
   CHECK(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n, ext.data()));

   float priority = 1;
   VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
   q.queueCount = 1;
   q.pQueuePriorities = &priority;
   VkDeviceCreateInfo d{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
   d.queueCreateInfoCount = 1;
   d.pQueueCreateInfos = &q;
   const char *extensions[] = {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
      VK_KHR_RAY_QUERY_EXTENSION_NAME, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME};
   VkPhysicalDeviceBufferDeviceAddressFeatures address{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
   VkPhysicalDeviceAccelerationStructureFeaturesKHR accel{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
   VkPhysicalDeviceRayQueryFeaturesKHR query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
   for(auto name:extensions){
      bool present=false;
      for(auto &e:ext)if(!std::strcmp(e.extensionName,name))present=true;
      if(!present){std::fprintf(stderr,"Missing %s\n",name);return 2;}
   }
   address.pNext=&accel;
   accel.pNext=&query;
   VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&address};
   vkGetPhysicalDeviceFeatures2(gpu,&f);
   if(!address.bufferDeviceAddress||!accel.accelerationStructure||!query.rayQuery)return 2;
   address.bufferDeviceAddressCaptureReplay=address.bufferDeviceAddressMultiDevice=VK_FALSE;
   accel.accelerationStructureCaptureReplay=accel.accelerationStructureIndirectBuild=VK_FALSE;
   accel.accelerationStructureHostCommands=accel.descriptorBindingAccelerationStructureUpdateAfterBind=VK_FALSE;
   d.pNext=&address;
   d.enabledExtensionCount=3;
   d.ppEnabledExtensionNames=extensions;
   VkDevice device;
   CHECK(vkCreateDevice(gpu, &d, nullptr, &device));
   const VkDescriptorSetLayoutBinding bindings[]={
      {0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr},
      {1,VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr}
   };
   VkDescriptorSetLayoutCreateInfo desc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
   desc.bindingCount=2;desc.pBindings=bindings;
   constexpr unsigned set_count=1;
   VkDescriptorSetLayout sets[1]{};
   CHECK(vkCreateDescriptorSetLayout(device,&desc,nullptr,sets));
   VkPushConstantRange pc{VK_SHADER_STAGE_COMPUTE_BIT, 0, 8u};
   VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
   info.setLayoutCount = set_count;
   info.pSetLayouts = sets;
   info.pushConstantRangeCount = 1;
   info.pPushConstantRanges = &pc;
   VkPipelineLayout layout;
   CHECK(vkCreatePipelineLayout(device, &info, nullptr, &layout));
   VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
   module.codeSize = data.size() * sizeof(uint32_t);
   module.pCode = data.data();
   VkShaderModule shader;
   CHECK(vkCreateShaderModule(device, &module, nullptr, &shader));
   VkComputePipelineCreateInfo compute{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
   compute.layout = layout;
   compute.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   compute.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
   compute.stage.module = shader;
   compute.stage.pName = "main";
   VkPipeline pipeline;
   CHECK(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &compute, nullptr, &pipeline));
   const int status=readback(gpu,device,pipeline,layout,sets[0],false,false,true,false);
   vkDestroyPipeline(device, pipeline, nullptr);
   vkDestroyShaderModule(device, shader, nullptr);
   vkDestroyPipelineLayout(device, layout, nullptr);
   for (unsigned i = 0; i < set_count; ++i)
      vkDestroyDescriptorSetLayout(device, sets[i], nullptr);
   vkDestroyDevice(device, nullptr);
   vkDestroyInstance(instance, nullptr);
   return status;
}

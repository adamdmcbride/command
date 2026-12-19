// SPDX-License-Identifier: MIT
// DRM shims are compile-only. Private board execution uses a fixed test
// shader and a separate package, never an arbitrary game or user shader.
#ifdef COMMAND_WINDOWS_EDGE
#include "compute/windows_edge.h"
#endif
#include <vulkan/vulkan.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

int readback(VkPhysicalDevice, VkDevice, VkPipeline, VkPipelineLayout, VkDescriptorSetLayout, bool, bool, bool, bool);

static constexpr char source[] = R"glsl(#version 460
#extension GL_EXT_ray_query : require
layout(local_size_x=8) in;
layout(push_constant) uniform Root { uvec2 address; } root;
layout(set=0, binding=0, std430) writeonly buffer Results { uvec4 hits[]; };
void main() {
    uint i = gl_GlobalInvocationID.x;
    vec3 origin = vec3(float(i) * 0.25, 0.0, 0.0);
    rayQueryEXT q;
    rayQueryInitializeEXT(q, accelerationStructureEXT(root.address), gl_RayFlagsOpaqueEXT,
                          255, origin, 0.001, vec3(0.0, 0.0, 1.0), 100.0);
    while (rayQueryProceedEXT(q)) {}
    uvec4 result = uvec4(0);
    if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionTriangleEXT) {
        result = uvec4(1, rayQueryGetIntersectionPrimitiveIndexEXT(q, true),
                       rayQueryGetIntersectionInstanceCustomIndexEXT(q, true),
                       floatBitsToUint(rayQueryGetIntersectionTEXT(q, true)));
    }
    hits[i] = result;
}
)glsl";

#define CHECK(call) do { VkResult r = (call); if (r != VK_SUCCESS) { \
   std::fprintf(stderr, "%s failed (%d)\n", #call, int(r)); return 1; } } while (0)

int main(int argc, char **argv)
{
#ifdef COMMAND_WINDOWS_EDGE
   Turns turns;
   try {
      if(argc!=2||!edgeSetup(turns,argv[1]))return 2;
   } catch(const std::exception &e) {
      std::fprintf(stderr,"%s\n",e.what());
      return 2;
   }
   constexpr bool submitEdge=true;
   constexpr bool physical=false, binding=true, packed=false, recordOnly=false, cpu=false;
   constexpr bool piPacked=false, piBuild=false, pcBuild=false, v3d=false, nvk=false;
   constexpr bool lightmap=false, debug=false, nativeModule=false;
   const auto data=edgeProgram(argv[1]);
#else
   constexpr bool submitEdge=false;
   if (argc == 2 && std::strcmp(argv[1], "--shader") == 0) {
      std::fputs(source, stdout);
      return 0;
   }
   if (argc==2 && !std::strcmp(argv[1],"--binding-shader")) {
      std::string shader(source);
      auto pos=shader.find("layout(push_constant)");
      shader.replace(pos,shader.find('\n',pos)-pos,"layout(set=0, binding=1) uniform accelerationStructureEXT scene;");
      const std::string addr="accelerationStructureEXT(root.address)";
      shader.replace(shader.find(addr),addr.size(),"scene");
      std::fputs(shader.c_str(),stdout);
      return 0;
   }
   const char *shim = std::getenv("LD_PRELOAD");
   const char *chip = std::getenv("NOUVEAU_CHIPSET");
   const bool v3d = shim && std::strstr(shim, "libv3d_noop_drm_shim.so");
   const bool nvk = shim && std::strstr(shim, "libnouveau_noop_drm_shim.so") &&
                    chip && std::strcmp(chip, "134") == 0;
   const bool piPacked = argc == 2 && !std::strcmp(argv[1], "--private-v3dv");
   const bool piBuild = argc == 2 && !std::strcmp(argv[1], "--private-v3dv-khr");
   const bool pcBuild = argc == 2 && !std::strcmp(argv[1], "--private-nvk-khr");
   const bool physical = piPacked || piBuild || pcBuild;
   const bool binding = piBuild || pcBuild || (argc == 3 && !std::strcmp(argv[2], "binding"));
   const bool recordOnly = binding && (v3d || nvk);
   const bool packed = piPacked || (argc == 3 && !std::strcmp(argv[2], "packed"));
   const bool cpu = argc == 3 && (packed || binding || !std::strcmp(argv[2], "readback")) && !v3d && !nvk;
   if (physical) {
      const char *icd = std::getenv("VK_DRIVER_FILES");
      const char *mode = std::getenv("COMMAND_PRIVATE_PROBE");
      const char *enabled = std::getenv("COMMAND_MESA_COMPUTE_AS");
#ifdef COMMAND_ORDER_TEST
      const char *order=std::getenv("COMMAND_MESA_ORDER");
      const char *count=std::getenv("COMMAND_ORDER_COUNT");
      if (!piBuild || !order || std::strcmp(order,"1") || !count || std::strcmp(count,"257") ||
          std::getenv("COMMAND_ORDER_STATIC"))return 2;
      const char *required="ordered-binding";
#else
      const char *required=packed ? "packed-address" : "khr-binding";
#endif
      if (shim || !icd || std::strcmp(icd, pcBuild ? "./command-nouveau.json" : "./command-broadcom.json") ||
          !mode || std::strcmp(mode, required) ||
          (packed ? enabled != nullptr : !enabled || std::strcmp(enabled, "1"))) {
         std::fputs("Private probe package required, no DRM shim or preload allowed.\n", stderr);
         return 2;
      }
   }
   const bool lightmap = argc == 3 && std::strcmp(argv[2], "lightmap") == 0;
   const bool debug = argc == 3 && std::strcmp(argv[2], "debug") == 0;
   const bool nativeModule = (lightmap || debug) && (nvk || v3d) &&
                             std::getenv("COMMAND_MESA_COMPUTE_AS") &&
                             !std::strcmp(std::getenv("COMMAND_MESA_COMPUTE_AS"), "1");
   if (!cpu && !physical && ((argc != 2 && !lightmap && !debug && !recordOnly) || v3d == nvk)) {
      std::fprintf(stderr, "Use --shader or a SPIR-V file with a V3D or GP104 noop DRM shim.\n");
      return 2;
   }
   std::ifstream file(physical ? (packed ? "address.spv" : "binding.spv") : argv[1], std::ios::binary | std::ios::ate);
   auto length = file.tellg();
   if (!file || length < 20 || length > 1024 * 1024 || length % 4) return 2;
   std::vector<uint32_t> data(size_t(length) / 4);
   if (!file.seekg(0).read(reinterpret_cast<char *>(data.data()), length)) return 2;
#endif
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
#ifdef COMMAND_WINDOWS_EDGE
   if(props.vendorID!=0x10de || props.deviceID!=0x1b82 ||
      props.deviceType!=VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU || props.apiVersion<VK_API_VERSION_1_2)return 2;
#endif
   if (cpu && props.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU) return 2;
   if ((v3d || piBuild || piPacked) && std::strncmp(props.deviceName, "V3D 7.1", 7) != 0) return 2;
   if (physical) {
      if (props.apiVersion < VK_API_VERSION_1_2) return 2;
      VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
      VkPhysicalDeviceProperties2 info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driver};
      vkGetPhysicalDeviceProperties2(gpu, &info);
      if (pcBuild) {
         if (driver.driverID != VK_DRIVER_ID_MESA_NVK || props.vendorID != 0x10de ||
             props.deviceID != 0x1b82 || props.deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) return 2;
      } else if (driver.driverID != VK_DRIVER_ID_MESA_V3DV || props.vendorID != 0x14e4 ||
                 props.deviceType != VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) return 2;
      std::printf("Mesa driver=%s pci=%04x:%04x\n", driver.driverName, props.vendorID, props.deviceID);
   }
   if (nvk && std::strncmp(props.deviceName, "NVK", 3) != 0) return 2;
   uint32_t n = 0;
   CHECK(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n, nullptr));
   std::vector<VkExtensionProperties> ext(n);
   CHECK(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n, ext.data()));
   if (!cpu && !binding && !nativeModule) for (auto &e : ext)
      if (!std::strcmp(e.extensionName, VK_KHR_RAY_QUERY_EXTENSION_NAME) ||
          !std::strcmp(e.extensionName, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) ||
          !std::strcmp(e.extensionName, VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME))
         return 3;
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
   if (cpu || binding || nativeModule) {
      address.bufferDeviceAddress = accel.accelerationStructure = query.rayQuery = VK_TRUE;
      address.pNext = &accel;
      accel.pNext = &query;
      d.pNext = &address;
      d.enabledExtensionCount = 3;
      d.ppEnabledExtensionNames = extensions;
   }
   if (physical) {
      VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
      f.pNext = &address;
      vkGetPhysicalDeviceFeatures2(gpu, &f);
      if (!address.bufferDeviceAddress || (binding && (!accel.accelerationStructure || !query.rayQuery)))
         return 2;
      // Querying support fills optional fields. Request only the features used by the probe.
      address.bufferDeviceAddressCaptureReplay = address.bufferDeviceAddressMultiDevice = VK_FALSE;
      accel.accelerationStructureCaptureReplay = accel.accelerationStructureIndirectBuild = VK_FALSE;
      accel.accelerationStructureHostCommands = accel.descriptorBindingAccelerationStructureUpdateAfterBind = VK_FALSE;
      d.pNext = &address;
   }
   VkDevice device;
   CHECK(vkCreateDevice(gpu, &d, nullptr, &device));
   // Mirror vkQuake's compute layouts. In these private compile tests the
   // root buffer replaces its one AS descriptor at set 1, binding 0.
   constexpr VkDescriptorType image = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
   constexpr VkDescriptorType sample = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
   constexpr VkDescriptorType buffer = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   constexpr VkDescriptorType uniform = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
   const std::array<VkDescriptorType, 10> types{
      image, sample, sample, buffer, buffer, uniform, uniform, buffer, buffer, buffer};
   std::array<VkDescriptorSetLayoutBinding, 10> bindings{};
   for (uint32_t i = 0; i < bindings.size(); ++i)
      bindings[i] = {i, types[i], i == 2 ? 3u : 1u, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
   const VkDescriptorSetLayoutBinding storage{0, buffer, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
   VkDescriptorSetLayoutCreateInfo desc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
   const VkDescriptorSetLayoutBinding native[] = {
      storage, {1, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}
   };
   const VkDescriptorSetLayoutBinding acceleration{0,VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,1,
                                                    VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
   const unsigned set_count = lightmap || debug ? 2 : 1;
   VkDescriptorSetLayout sets[2]{};
   for (unsigned i = 0; i < set_count; ++i) {
      desc.bindingCount = lightmap && i == 0 ? bindings.size() : 1;
      desc.pBindings = i == 0 && set_count == 2 ? bindings.data() : &storage;
      if (nativeModule && i == 1) desc.pBindings = &acceleration;
      if (binding) {
         desc.bindingCount=2;
         desc.pBindings=native;
      }
      CHECK(vkCreateDescriptorSetLayout(device, &desc, nullptr, &sets[i]));
   }
   VkPushConstantRange pc{VK_SHADER_STAGE_COMPUTE_BIT, 0, lightmap ? 48u : debug ? 60u : 8u};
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
   const int status = cpu || physical || recordOnly || submitEdge ? readback(gpu, device, pipeline, layout, sets[0],
                                                packed, piPacked || piBuild, binding, recordOnly) : 0;
   vkDestroyPipeline(device, pipeline, nullptr);
   vkDestroyShaderModule(device, shader, nullptr);
   vkDestroyPipelineLayout(device, layout, nullptr);
   for (unsigned i = 0; i < set_count; ++i)
      vkDestroyDescriptorSetLayout(device, sets[i], nullptr);
   vkDestroyDevice(device, nullptr);
   vkDestroyInstance(instance, nullptr);
   if (cpu || physical || recordOnly || submitEdge) return status;
   if (nativeModule) {
      std::printf("%s_COMPILE_ONLY descriptor=KHR submissions=0\n", v3d ? "V3DV" : "NVK_GP104");
      return 0;
   }
   std::printf("%s_COMPILE_ONLY public_rt=off submissions=0\n", v3d ? "V3DV" : "NVK_GP104");
}

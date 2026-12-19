// SPDX-License-Identifier: MIT
// The KHR build and the private prepacked path share the same eight-ray oracle.
#include "packed_scene.h"
#include <vulkan/vulkan.h>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#ifdef COMMAND_ORDER_TEST
#include "compute/order_check.h"
#endif

#define CHECK(call) do { VkResult r = (call); if (r != VK_SUCCESS) { \
   std::fprintf(stderr, "%s failed (%d)\n", #call, int(r)); return 1; } } while (0)

int readback(VkPhysicalDevice gpu, VkDevice device, VkPipeline pipeline,
             VkPipelineLayout layout, VkDescriptorSetLayout set_layout, bool packed, bool v3d,
             bool binding, bool recordOnly)
{
#define GET(name) auto name = reinterpret_cast<PFN_vk##name>(vkGetDeviceProcAddr(device, "vk" #name)); \
   if (!packed && !name) return 1
   GET(CreateAccelerationStructureKHR);
   GET(DestroyAccelerationStructureKHR);
   GET(GetAccelerationStructureDeviceAddressKHR);
   GET(GetAccelerationStructureBuildSizesKHR);
   GET(CmdBuildAccelerationStructuresKHR);
#undef GET
   VkPhysicalDeviceAccelerationStructurePropertiesKHR limits{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
   VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
   if (!packed) props.pNext = &limits;
   vkGetPhysicalDeviceProperties2(gpu, &props);

   // The tiny scene shares one coherent allocation. Keep the two scratch
   // regions disjoint and align them using the actual device address.
#ifdef COMMAND_ORDER_TEST
#if defined(COMMAND_DEVICE_PROBE)
   if (!binding || packed || v3d || recordOnly ||
       (props.properties.deviceType!=VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU &&
        props.properties.deviceType!=VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)) return 1;
#elif defined(COMMAND_WINDOWS_EDGE)
   if (!binding || packed || v3d || recordOnly || props.properties.vendorID!=0x10de ||
       props.properties.deviceID!=0x1b82 || order_check::count()!=257)return 1;
#else
   if (!binding || packed || (!v3d && !recordOnly && props.properties.deviceType!=VK_PHYSICAL_DEVICE_TYPE_CPU)) return 1;
#endif
   const unsigned triangles = order_check::count();
#ifdef COMMAND_PROCEDURAL_TEST
   if (triangles<128 || triangles>65536 || props.properties.deviceType!=VK_PHYSICAL_DEVICE_TYPE_CPU) return 1;
   const VkDeviceSize size=64<<20, objects=2<<20, output=objects+2048, slot=12<<20, start=4<<20;
#else
   if (triangles<128 || triangles>8192) return 1;
   const bool small=triangles<=257;
#ifdef COMMAND_SAH_LEVELS
   constexpr VkDeviceSize arena=32<<20, reserve=6<<20;
#else
   constexpr VkDeviceSize arena=16<<20, reserve=3<<20;
#endif
   const VkDeviceSize size=small?512<<10:arena, objects=small?16<<10:512<<10, output=objects+2048;
   const VkDeviceSize slot=small?96<<10:reserve, start=small?32<<10:1<<20;
#endif
#else
   constexpr unsigned triangles=2;
#ifdef COMMAND_MIRROR_TEST
   // Separate native, compute and address table storage in the CPU-only test.
   constexpr VkDeviceSize slot=256<<10,start=8192,size=2<<20;
#else
   const VkDeviceSize slot=binding ? 1024 : 131072, start=binding ? 5120 : 8192;
   const VkDeviceSize size = packed ? 8192 : binding ? 16384 : 1 << 20;
#endif
   constexpr VkDeviceSize output = 4096, objects = 1024;
#endif
   VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
   bc.size = size;
   bc.usage = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
   if (!packed) bc.usage |=
              VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
              VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR;
   VkBuffer buffer;
   CHECK(vkCreateBuffer(device, &bc, nullptr, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(device, buffer, &req);
   VkPhysicalDeviceMemoryProperties mem;
   vkGetPhysicalDeviceMemoryProperties(gpu, &mem);
   VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
   flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
   VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
   alloc.pNext = &flags;
   alloc.allocationSize = req.size;
   constexpr auto host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
   for (; alloc.memoryTypeIndex < mem.memoryTypeCount; ++alloc.memoryTypeIndex) {
      const auto i = alloc.memoryTypeIndex;
      if ((req.memoryTypeBits & (1u << i)) && (mem.memoryTypes[i].propertyFlags & host) == host)
         break;
   }
   if (alloc.memoryTypeIndex == mem.memoryTypeCount) return 1;
   VkDeviceMemory memory;
   CHECK(vkAllocateMemory(device, &alloc, nullptr, &memory));
   CHECK(vkBindBufferMemory(device, buffer, memory, 0));
   void *mapped;
   CHECK(vkMapMemory(device, memory, 0, size, 0, &mapped));
   auto *bytes = static_cast<uint8_t *>(mapped);
   VkBufferDeviceAddressInfo addr{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
   addr.buffer = buffer;
   const auto base = vkGetBufferDeviceAddress(device, &addr);
   if (!base || (v3d && base > UINT32_MAX - size)) return 1;
#ifdef COMMAND_PROCEDURAL_TEST
   constexpr VkAabbPositionsKHR boxes[]={{-.35f,-1,3.9f,.35f,1,4.1f},{-.35f,-1,1.9f,.35f,1,2.1f}};
   std::memcpy(bytes,boxes,sizeof(boxes));
#else
   if (packed) scene::pack(bytes, base);
   else std::memcpy(bytes, scene::vertices, sizeof(scene::vertices));
#endif
#ifdef COMMAND_ORDER_TEST
   order_check::scatter(bytes,triangles);
#endif
   std::memset(bytes + output, 0xff, 128);

   VkDescriptorPoolSize entry[] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
                                   {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1}};
   VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
   pc.maxSets = 1;
   pc.poolSizeCount = binding ? 2 : 1;
   pc.pPoolSizes = entry;
   VkDescriptorPool pool;
   CHECK(vkCreateDescriptorPool(device, &pc, nullptr, &pool));
   VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
   sa.descriptorPool = pool;
   sa.descriptorSetCount = 1;
   sa.pSetLayouts = &set_layout;
   VkDescriptorSet set;
   CHECK(vkAllocateDescriptorSets(device, &sa, &set));
   VkDescriptorBufferInfo result{buffer, output, 128};
   VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
   write.dstSet = set;
   write.descriptorCount = 1;
   write.descriptorType = entry[0].type;
   write.pBufferInfo = &result;
   vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);

   VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   CHECK(vkCreateCommandPool(device, &cp, nullptr, &commands));
   VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
   ca.commandPool = commands;
   ca.commandBufferCount = 1;
   VkCommandBuffer cmd;
   CHECK(vkAllocateCommandBuffers(device, &ca, &cmd));
   VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   CHECK(vkBeginCommandBuffer(cmd, &begin));
   VkAccelerationStructureKHR structures[2]{};
   VkDeviceAddress root = 0;
   constexpr auto build = VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
   constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
   auto barrier = [&](VkPipelineStageFlags from, VkAccessFlags src, VkPipelineStageFlags to, VkAccessFlags dst) {
      VkMemoryBarrier sync{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
      sync.srcAccessMask = src;
      sync.dstAccessMask = dst;
      vkCmdPipelineBarrier(cmd, from, to, 0, 1, &sync, 0, nullptr, 0, nullptr);
   };
   if (packed) {
      root = base + sizeof(scene::Bottom);
      barrier(VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_WRITE_BIT, compute, VK_ACCESS_SHADER_READ_BIT);
   }
   for (unsigned top = 0; !packed && top < 2; ++top) {
      VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
      geometry.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
      if (!top) {
#ifdef COMMAND_PROCEDURAL_TEST
         geometry.geometryType=VK_GEOMETRY_TYPE_AABBS_KHR;
         auto &aabbs=geometry.geometry.aabbs;
         aabbs.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_AABBS_DATA_KHR;
         aabbs.data.deviceAddress=base;
         aabbs.stride=sizeof(VkAabbPositionsKHR);
#else
         geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
         auto &tri = geometry.geometry.triangles;
         tri.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
         tri.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
         tri.vertexData.deviceAddress = base;
         tri.vertexStride = sizeof(scene::Vec);
         tri.maxVertex = triangles*3-1;
         tri.indexType = VK_INDEX_TYPE_NONE_KHR;
#endif
      } else {
         // The nearer third instance is invisible to all rays.
         VkAccelerationStructureInstanceKHR instance[3]{};
         for (unsigned i = 0; i < 3; ++i) {
            auto &v = instance[i];
            v.accelerationStructureReference = root;
            v.instanceCustomIndex = 17 + i;
#ifdef COMMAND_WIDE
            // Disjoint bits must both survive reduction into the parent.
            v.mask = i==0 ? 1 : i==1 ? 128 : 0;
#else
            v.mask = i == 2 ? 0 : 255;
#endif
            for (unsigned j = 0; j < 3; ++j) {
               v.transform.matrix[j][j] = 1;
               v.transform.matrix[j][3] = scene::translations[i][j];
            }
#ifdef COMMAND_ORDER_TEST
            if(std::getenv("COMMAND_TEST_FAR_ORIGIN")){
               v.transform.matrix[0][0]=3.f;
               v.transform.matrix[0][3]+=65535.f;
            }
#endif
         }
         std::memcpy(bytes + objects, instance, sizeof(instance));
         geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
         auto &inst = geometry.geometry.instances;
         inst.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
         inst.data.deviceAddress = base + objects;
      }
      VkAccelerationStructureBuildGeometryInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
      info.type = top ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
      info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
      info.geometryCount = 1;
      info.pGeometries = &geometry;
#ifdef COMMAND_ORDER_TEST
      if(!top) info.flags=order_check::flags();
#endif
      VkAccelerationStructureBuildRangeInfoKHR range{top ? 3u : triangles,0,0,0};
      const auto *ranges = &range;
      VkAccelerationStructureBuildSizesInfoKHR sizes{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
      GetAccelerationStructureBuildSizesKHR(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                                            &info, &range.primitiveCount, &sizes);
      VkAccelerationStructureCreateInfoKHR ci{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
      ci.type = info.type;
      ci.buffer = buffer;
      // The small two-triangle fixture fits both packed and aligned slots.
      ci.offset = start + top * slot;
      ci.size = sizes.accelerationStructureSize;
#ifdef COMMAND_DEVICE_PROBE
      if(!top)std::printf("blas_bytes=%llu\n",static_cast<unsigned long long>(ci.size));
#endif
      const VkDeviceAddress mask = limits.minAccelerationStructureScratchOffsetAlignment - 1;
      VkDeviceAddress scratch = base + size / 2 + top * size / 4;
      info.scratchData.deviceAddress = (scratch + mask) & ~mask;
      if (!ci.size || ci.size > slot || info.scratchData.deviceAddress + sizes.buildScratchSize > scratch + size/4)
         return 1;
      CHECK(CreateAccelerationStructureKHR(device, &ci, nullptr, &structures[top]));
      info.dstAccelerationStructure = structures[top];
      VkAccelerationStructureDeviceAddressInfoKHR ai{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
      ai.accelerationStructure = structures[top];
      root = GetAccelerationStructureDeviceAddressKHR(device, &ai);
      if (!root) return 1;
      CmdBuildAccelerationStructuresKHR(cmd, 1, &info, &ranges);
      barrier(build, VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR, top ? compute : build,
              VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR);
   }
   if (binding) {
      VkWriteDescriptorSetAccelerationStructureKHR as{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
      as.accelerationStructureCount = 1;
      as.pAccelerationStructures = &structures[1];
      write.dstBinding = 1;
      write.descriptorType = entry[1].type;
      write.pNext = &as;
      write.pBufferInfo = nullptr;
      vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
   }
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
#if defined(COMMAND_ORDER_TEST) && defined(COMMAND_WIDE)
   // The layout always declares the root push constant, even in binding mode.
   vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(root), &root);
#else
   if (!binding) vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(root), &root);
#endif
   vkCmdDispatch(cmd, 1, 1, 1);
   barrier(compute, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
   CHECK(vkEndCommandBuffer(cmd));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);
   VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
   submit.commandBufferCount = 1;
   submit.pCommandBuffers = &cmd;
   if (!recordOnly) {
      CHECK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
      CHECK(vkQueueWaitIdle(queue));
   }
   std::array<uint32_t, 32> expected{};
   for (unsigned i : {0u,4u}) {
      expected[i*4] = 1;
      expected[i*4+1] = 1;
      expected[i*4+2] = 17 + i/4;
      expected[i*4+3] = 0x40000000; // t = 2
#ifdef COMMAND_ORDER_TEST
      if(std::getenv("COMMAND_TEST_ORIGIN_PLANE"))expected[i*4+3]=0;
#endif
   }
   bool ok = recordOnly || !std::memcmp(bytes + output, expected.data(), sizeof(expected));
#ifdef COMMAND_ORDER_TEST
   if(!recordOnly)ok=ok && order_check::verify(bytes,bytes+start,triangles);
#ifdef COMMAND_WIDE
   if(!recordOnly)ok=ok && order_check::checkMasks(bytes+start+slot);
#endif
#endif
   vkDestroyCommandPool(device, commands, nullptr);
   vkDestroyDescriptorPool(device, pool, nullptr);
   for (auto as : structures) if (as) DestroyAccelerationStructureKHR(device, as, nullptr);
   vkUnmapMemory(device, memory);
   vkDestroyBuffer(device, buffer, nullptr);
   vkFreeMemory(device, memory, nullptr);
   if (recordOnly) {
      std::puts("NATIVE_RECORD_ONLY blas=1 tlas=1 descriptor=KHR submissions=0");
      return 0;
   }
   if (!ok) {
      std::fputs("Unexpected closest hit, instance ID, distance or miss\n", stderr);
      return 1;
   }
   std::printf("%s rays=8 hits=2 misses=6 masked_instance=1 buffer=%llu\n",
#if defined(COMMAND_DEVICE_PROBE)
               "DEVICE_BINDING_PASS",
#elif defined(COMMAND_WINDOWS_EDGE)
               "COMMAND_EDGE_PASS",
#else
               v3d ? (binding ? "V3DV_BINDING_PASS" : "V3DV_PACKED_PASS") :
               binding ? (props.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ?
                          "NATIVE_BINDING_PASS" : "NVK_BINDING_PASS") :
               packed ? "CPU_PACKED_PASS" : "QUERY_READBACK_PASS",
#endif
               static_cast<unsigned long long>(size));
   return 0;
}

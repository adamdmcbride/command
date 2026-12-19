/* Ray tracing limits against the Vulkan spec (Required Limits table), with
 * V3DV_RT=1: VkPhysicalDeviceRayTracingPipelinePropertiesKHR and
 * VkPhysicalDeviceAccelerationStructurePropertiesKHR. Prints every value.
 * maxPrimitiveCount was 2^24 - 1 before 0078 (spec minimum 2^29 - 1).
 *   rtlimits ICD SPV_DIR
 */
#include "vkt.h"

int main(int argc, char **argv)
{
   setenv("V3DV_RT", "1", 1);
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   VkPhysicalDeviceAccelerationStructurePropertiesKHR as = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR };
   VkPhysicalDeviceRayTracingPipelinePropertiesKHR rt = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR, .pNext = &as };
   VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &rt };
   t.vkGetPhysicalDeviceProperties2(t.pd, &p2);
#define MIN(f, v) do { printf("LIMIT %s %llu (min %llu)\n", #f, (unsigned long long)(f), (unsigned long long)(v)); \
   checks++; VKT_CHECK((uint64_t)(f) >= (uint64_t)(v), #f " %llu below %llu", (unsigned long long)(f), (unsigned long long)(v)); } while (0)
#define MAX(f, v) do { printf("LIMIT %s %llu (max %llu)\n", #f, (unsigned long long)(f), (unsigned long long)(v)); \
   checks++; VKT_CHECK((uint64_t)(f) <= (uint64_t)(v) && (f) != 0, #f " %llu above %llu or 0", (unsigned long long)(f), (unsigned long long)(v)); } while (0)
   printf("LIMIT shaderGroupHandleSize %u (exactly 32)\n", rt.shaderGroupHandleSize);
   checks++; VKT_CHECK(rt.shaderGroupHandleSize == 32, "shaderGroupHandleSize %u", rt.shaderGroupHandleSize);
   MIN(rt.maxRayRecursionDepth, 1);
   MIN(rt.maxShaderGroupStride, 4096);
   MAX(rt.shaderGroupBaseAlignment, 64);
   MAX(rt.shaderGroupHandleCaptureReplaySize, 64);
   MIN(rt.maxRayDispatchInvocationCount, 1u << 30);
   MAX(rt.shaderGroupHandleAlignment, 32);
   MIN(rt.maxRayHitAttributeSize, 32);
   checks++; VKT_CHECK(rt.shaderGroupBaseAlignment % rt.shaderGroupHandleAlignment == 0, "base alignment not a multiple of handle alignment");
   checks++; VKT_CHECK(rt.maxShaderGroupStride >= rt.shaderGroupHandleSize, "stride below handle size");
   MIN(as.maxGeometryCount, (1u << 24) - 1);
   MIN(as.maxInstanceCount, (1u << 24) - 1);
   MIN(as.maxPrimitiveCount, (1u << 29) - 1);
   MIN(as.maxPerStageDescriptorAccelerationStructures, 16);
   MIN(as.maxPerStageDescriptorUpdateAfterBindAccelerationStructures, 500000);
   MIN(as.maxDescriptorSetAccelerationStructures, 16);
   MIN(as.maxDescriptorSetUpdateAfterBindAccelerationStructures, 500000);
   MAX(as.minAccelerationStructureScratchOffsetAlignment, 256);
   return vkt_done(&t, "rtlimits", checks);
}

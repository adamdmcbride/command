/* Guard for Godot 4.8's single clustered renderer path (owner R-0681/R-0683): the
 * limits and features its RenderingDevice checks, so no kit can push Godot off
 * that path. Descriptor indexing on by default (patch 0034): 1 << 20 sampled
 * images per stage (Godot needs 48), plus subgroup vote/arithmetic/ballot in
 * fragment and compute shaders (cluster_render, scene_forward_clustered),
 * 256-invocation workgroups (sort.glsl), half floats (shaderFloat16 +
 * shaderInt16 + storageBuffer16BitAccess), multiview, vertex pipeline stores,
 * the Vulkan memory model, buffer device address and depth resolve.
 *   godotcaps ICD SPV_DIR
 */
#include "vkt.h"

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   const VkPhysicalDeviceLimits *L = &t.props.limits;
   checks++; VKT_CHECK(L->maxPerStageDescriptorSampledImages >= (1u << 20), "sampled images per stage %u < 1<<20 (0034 default)", L->maxPerStageDescriptorSampledImages);
   checks++; VKT_CHECK(L->maxPerStageDescriptorSampledImages >= 48, "sampled images per stage %u < 48", L->maxPerStageDescriptorSampledImages);
   checks++; VKT_CHECK(L->maxComputeWorkGroupInvocations >= 256 && L->maxComputeWorkGroupSize[0] >= 256, "compute invocations %u", L->maxComputeWorkGroupInvocations);
   checks++; VKT_CHECK(L->maxComputeSharedMemorySize >= 16384, "shared memory %u", L->maxComputeSharedMemorySize);
   checks++; VKT_CHECK(L->maxPushConstantsSize >= 128, "push constants %u", L->maxPushConstantsSize);
   checks++; VKT_CHECK(L->maxBoundDescriptorSets >= 8, "descriptor sets %u", L->maxBoundDescriptorSets);
   checks++; VKT_CHECK(L->maxUniformBufferRange >= 65536, "uniform buffer range %u", L->maxUniformBufferRange);
   checks++; VKT_CHECK(L->maxImageDimension2D >= 8192, "2D image size %u", L->maxImageDimension2D);
   checks++; VKT_CHECK(L->maxColorAttachments >= 8, "color attachments %u", L->maxColorAttachments);

   VkPhysicalDeviceVulkan11Properties p11 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES };
   VkPhysicalDeviceVulkan12Properties p12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES, .pNext = &p11 };
   VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p12 };
   t.vkGetPhysicalDeviceProperties2(t.pd, &p2);
   const VkSubgroupFeatureFlags ops = VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_VOTE_BIT |
                                      VK_SUBGROUP_FEATURE_ARITHMETIC_BIT | VK_SUBGROUP_FEATURE_BALLOT_BIT;
   checks++; VKT_CHECK((p11.subgroupSupportedStages & (VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT)) ==
                       (VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT), "subgroup stages 0x%x", p11.subgroupSupportedStages);
   checks++; VKT_CHECK((p11.subgroupSupportedOperations & ops) == ops, "subgroup ops 0x%x", p11.subgroupSupportedOperations);
   checks++; VKT_CHECK(p12.supportedDepthResolveModes & VK_RESOLVE_MODE_SAMPLE_ZERO_BIT, "depth resolve modes 0x%x", p12.supportedDepthResolveModes);

   VkPhysicalDeviceVulkan12Features f12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
   VkPhysicalDeviceVulkan11Features f11 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, .pNext = &f12 };
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f11 };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &f2);
   checks++; VKT_CHECK(f12.shaderFloat16 && f2.features.shaderInt16 && f11.storageBuffer16BitAccess, "half floats");
   checks++; VKT_CHECK(f12.descriptorIndexing && f12.runtimeDescriptorArray && f12.shaderSampledImageArrayNonUniformIndexing, "descriptor indexing");
   checks++; VKT_CHECK(f11.multiview, "multiview");
   checks++; VKT_CHECK(f2.features.vertexPipelineStoresAndAtomics && f2.features.fragmentStoresAndAtomics, "pipeline stores");
   checks++; VKT_CHECK(f12.vulkanMemoryModel && f12.vulkanMemoryModelDeviceScope, "memory model");
   checks++; VKT_CHECK(f12.bufferDeviceAddress && f12.timelineSemaphore, "device address / timeline");
   checks++; VKT_CHECK(f2.features.independentBlend && f2.features.imageCubeArray && f2.features.sampleRateShading &&
                       f2.features.depthClamp && f2.features.fillModeNonSolid && f2.features.samplerAnisotropy, "core features");
   printf("GODOTCAPS sampled=%u storagebuf=%u push=%u inv=%u shared=%u samples=0x%x\n", L->maxPerStageDescriptorSampledImages,
          L->maxPerStageDescriptorStorageBuffers, L->maxPushConstantsSize, L->maxComputeWorkGroupInvocations,
          L->maxComputeSharedMemorySize, L->framebufferColorSampleCounts);
   return vkt_done(&t, "godotcaps", checks);
}

// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include "vulkan/vulkan.h"
#ifdef __cplusplus
extern "C" {
#endif
struct vk_device_dispatch_table;
bool command_bvh_enabled(void);
bool command_bvh_vertex_format(VkFormat);
void command_bvh_sizes(const VkAccelerationStructureBuildGeometryInfoKHR *,
                       const uint32_t *, VkAccelerationStructureBuildSizesInfoKHR *);
VkResult command_bvh_record(VkDevice, const struct vk_device_dispatch_table *,
                            VkCommandBuffer, uint32_t,
                            const VkAccelerationStructureBuildGeometryInfoKHR *,
                            const VkAccelerationStructureBuildRangeInfoKHR *const *, bool);
void command_bvh_finish(VkDevice, const struct vk_device_dispatch_table *);
#ifdef __cplusplus
}
#endif

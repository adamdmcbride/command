// SPDX-License-Identifier: MIT
#pragma once
// Subset used when building the same command_bvh.cpp outside the Mesa tree.
#include <vulkan/vulkan.h>
#define COMMAND_BVH_PROCS(X) X(CreatePipelineLayout) X(CreateShaderModule) X(CreateComputePipelines) \
   X(DestroyShaderModule) X(DestroyPipeline) X(DestroyPipelineLayout) X(CmdPipelineBarrier) \
   X(CmdPushConstants) X(CmdDispatch) X(CmdBindPipeline)
struct vk_device_dispatch_table {
#define DECLARE(f) PFN_vk##f f;
    COMMAND_BVH_PROCS(DECLARE)
    DECLARE(GetAccelerationStructureDeviceAddressKHR)
#undef DECLARE
};

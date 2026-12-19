// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <vulkan/vulkan_core.h>
#ifdef __cplusplus
extern "C" {
#endif
size_t xeHostAlignment(VkPhysicalDevice, PFN_vkEnumerateDeviceExtensionProperties,
                       PFN_vkGetPhysicalDeviceProperties2);
int xeLinearImage(VkPhysicalDevice, PFN_vkGetPhysicalDeviceImageFormatProperties2,
                  const VkImageCreateInfo *);
int xeRequest(void *, size_t);
int xeMatches(void *, size_t);
void xeImported(void *, size_t);
void xeRetire(void *, size_t);
int xeFinish(void);
#ifdef __cplusplus
}
#endif

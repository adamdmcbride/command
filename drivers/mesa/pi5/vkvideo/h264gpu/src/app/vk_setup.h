// Test-app side Vulkan setup: opens the loader, creates an instance and a
// device with one compute queue. The decoder backend itself only receives the
// resulting handles (see h264vk::DeviceCreateInfo).
// SPDX-License-Identifier: BSD-2-Clause
#pragma once

#include <vulkan/vulkan.h>

#include <string>

struct VkSetup {
  void *lib = nullptr;
  PFN_vkGetInstanceProcAddr gipa = nullptr;
  VkInstance instance = VK_NULL_HANDLE;
  VkPhysicalDevice phys = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  VkQueue queue = VK_NULL_HANDLE;
  uint32_t family = 0;
  std::string name;
  std::string driver;
  bool Create(std::string &error);
  void Destroy();
};

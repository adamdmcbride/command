// Copied from av1gpu/src/app/vk_setup.cpp; vp9gpu enables 8/16-bit storage.
// SPDX-License-Identifier: BSD-2-Clause
#include "vk_setup.h"

#include <dlfcn.h>

#include <vector>

bool VkSetup::Create(std::string &error) {
  lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
  if (!lib) {
    error = "cannot open libvulkan.so.1";
    return false;
  }
  gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
  auto createInstance = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = "vp9gpu";
  app.apiVersion = VK_API_VERSION_1_2;
  VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  ici.pApplicationInfo = &app;
  if (!createInstance || createInstance(&ici, nullptr, &instance) != VK_SUCCESS) {
    error = "vkCreateInstance failed";
    return false;
  }
  auto enumDevices = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(instance, "vkEnumeratePhysicalDevices"));
  auto getProps = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(gipa(instance, "vkGetPhysicalDeviceProperties2"));
  auto getQueues = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
      gipa(instance, "vkGetPhysicalDeviceQueueFamilyProperties"));
  auto createDevice = reinterpret_cast<PFN_vkCreateDevice>(gipa(instance, "vkCreateDevice"));
  auto getDeviceProc = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(instance, "vkGetDeviceProcAddr"));
  uint32_t n = 0;
  enumDevices(instance, &n, nullptr);
  std::vector<VkPhysicalDevice> devs(n);
  enumDevices(instance, &n, devs.data());
  for (VkPhysicalDevice d : devs) {
    VkPhysicalDeviceDriverProperties drv{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    p.pNext = &drv;
    getProps(d, &p);
    if (p.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU && devs.size() > 1) continue;
    uint32_t qn = 0;
    getQueues(d, &qn, nullptr);
    std::vector<VkQueueFamilyProperties> q(qn);
    getQueues(d, &qn, q.data());
    for (uint32_t i = 0; i < qn; ++i) {
      if (q[i].queueFlags & VK_QUEUE_COMPUTE_BIT) {
        phys = d;
        family = i;
        name = p.properties.deviceName;
        driver = std::string(drv.driverName) + " " + drv.driverInfo;
        break;
      }
    }
    if (phys) break;
  }
  if (!phys) {
    error = "no Vulkan device with a compute queue";
    return false;
  }
  const float prio = 1.0f;
  VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  qci.queueFamilyIndex = family;
  qci.queueCount = 1;
  qci.pQueuePriorities = &prio;
  // vp9gpu stores frames as 8-bit (profile 0/1) or 16-bit (profile 2/3)
  // storage buffers; V3D (v3dv) supports both, but has no 64-bit integers.
  VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
  VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
  f11.storageBuffer16BitAccess = VK_TRUE;
  f12.storageBuffer8BitAccess = VK_TRUE;
  f11.pNext = &f12;
  VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  dci.pNext = &f11;
  dci.queueCreateInfoCount = 1;
  dci.pQueueCreateInfos = &qci;
  if (createDevice(phys, &dci, nullptr, &device) != VK_SUCCESS) {
    error = "vkCreateDevice failed";
    return false;
  }
  auto getQueue = reinterpret_cast<PFN_vkGetDeviceQueue>(getDeviceProc(device, "vkGetDeviceQueue"));
  getQueue(device, family, 0, &queue);
  return true;
}

void VkSetup::Destroy() {
  if (device) {
    auto getDeviceProc = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(instance, "vkGetDeviceProcAddr"));
    auto wait = reinterpret_cast<PFN_vkDeviceWaitIdle>(getDeviceProc(device, "vkDeviceWaitIdle"));
    auto destroy = reinterpret_cast<PFN_vkDestroyDevice>(getDeviceProc(device, "vkDestroyDevice"));
    wait(device);
    destroy(device, nullptr);
    device = VK_NULL_HANDLE;
  }
  if (instance) {
    auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(gipa(instance, "vkDestroyInstance"));
    destroy(instance, nullptr);
    instance = VK_NULL_HANDLE;
  }
  if (lib) dlclose(lib);
  lib = nullptr;
}

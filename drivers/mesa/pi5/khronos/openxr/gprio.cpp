// Pi: what vkCreateDevice returns for each VkDeviceQueueGlobalPriorityCreateInfo value (no extension enabled,
// then with VK_KHR_global_priority), unprivileged. The spec wants VK_ERROR_NOT_PERMITTED for a priority the
// caller may not use; Monado relies on that to fall back from REALTIME. Build: g++ -std=c++20 gprio.cpp -lvulkan
#include <vulkan/vulkan.h>
#include <cstdio>
int main() {
    VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO}; ai.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ici.pApplicationInfo = &ai;
    VkInstance inst; if (vkCreateInstance(&ici, nullptr, &inst)) return 2;
    uint32_t n = 1; VkPhysicalDevice pd; vkEnumeratePhysicalDevices(inst, &n, &pd);
    VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(pd, &pp); std::printf("device %s\n", pp.deviceName);
    const VkQueueGlobalPriorityKHR prios[] = {VK_QUEUE_GLOBAL_PRIORITY_LOW_KHR, VK_QUEUE_GLOBAL_PRIORITY_MEDIUM_KHR,
                                              VK_QUEUE_GLOBAL_PRIORITY_HIGH_KHR, VK_QUEUE_GLOBAL_PRIORITY_REALTIME_KHR};
    const char* ext = "VK_KHR_global_priority";
    for (int e = 0; e < 2; e++)
        for (auto p : prios) {
            float qp = 1.0f;
            VkDeviceQueueGlobalPriorityCreateInfoKHR gp{VK_STRUCTURE_TYPE_DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO_KHR}; gp.globalPriority = p;
            VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; q.pNext = &gp; q.queueCount = 1; q.pQueuePriorities = &qp;
            VkDeviceCreateInfo d{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; d.queueCreateInfoCount = 1; d.pQueueCreateInfos = &q;
            if (e) { d.enabledExtensionCount = 1; d.ppEnabledExtensionNames = &ext; }
            VkDevice dev; VkResult r = vkCreateDevice(pd, &d, nullptr, &dev);
            std::printf("ext=%d priority=%d -> %d\n", e, int(p), int(r));
            if (r == VK_SUCCESS) vkDestroyDevice(dev, nullptr);
        }
    vkDestroyInstance(inst, nullptr);
}

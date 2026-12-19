// SPDX-License-Identifier: MIT
// Run only against the private Command Mesa ICD, without validation layers.
// Deliberately request an unsupported optional feature to exercise the opt-in.
#define NS_PRIVATE_IMPLEMENTATION
#define MTL_PRIVATE_IMPLEMENTATION
#include <Metal/Metal.hpp>
#include <vulkan/vulkan.h>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

static void check(bool condition, const char *reason) {
    if (!condition) throw std::runtime_error(reason);
}

int main() try {
    auto pool = NS::AutoreleasePool::alloc()->init();
    auto metal = MTL::CreateSystemDefaultDevice();
    check(metal && metal->supportsRaytracing(), "No Metal ray tracing");
    std::string name = metal->name()->utf8String();
    std::cout << name << " supportsRaytracing=1 Apple9=" << metal->supportsFamily(MTL::GPUFamilyApple9)
              << " Apple10=" << metal->supportsFamily(MTL::GPUFamilyApple10) << '\n';
    metal->release();
    pool->release();
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    VkInstance instance{};
    check(vkCreateInstance(&info, nullptr, &instance) == VK_SUCCESS, "instance");
    uint32_t count = 1;
    VkPhysicalDevice gpu{};
    check(vkEnumeratePhysicalDevices(instance, &count, &gpu) == VK_SUCCESS && count == 1, "need one GPU");
    VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driver};
    vkGetPhysicalDeviceProperties2(gpu, &props);
    check(name == props.properties.deviceName && std::string(driver.driverName) == "KosmicKrisp", "wrong GPU or driver");
    VkPhysicalDeviceRayQueryFeaturesKHR rays{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &rays};
    vkGetPhysicalDeviceFeatures2(gpu, &supported);
    check(!supported.features.pipelineStatisticsQuery && rays.rayQuery, "unexpected capabilities");
    count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, families.data());
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    while (queue.queueFamilyIndex < count && !families[queue.queueFamilyIndex].timestampValidBits) ++queue.queueFamilyIndex;
    check(queue.queueFamilyIndex < count, "no timestamps");
    float priority = 1;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    VkDeviceCreateInfo ci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    ci.queueCreateInfoCount = 1;
    ci.pQueueCreateInfos = &queue;
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    features.features.pipelineStatisticsQuery = VK_TRUE;
    VkPhysicalDeviceVulkan12Features prefix{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &features};
    for (bool compatibility : {false, true}) {
        setenv("COMMAND_QUERY_OPTIONAL_STATISTICS", compatibility ? "1" : "0", 1);
        for (bool chained : {false, true}) {
            ci.pEnabledFeatures = chained ? nullptr : &features.features;
            ci.pNext = chained ? &prefix : nullptr;
            VkDevice dev{};
            auto result = vkCreateDevice(gpu, &ci, nullptr, &dev);
            check(features.features.pipelineStatisticsQuery == VK_TRUE && prefix.pNext == &features, "caller modified");
            std::cout << "opt_in=" << compatibility << " features2=" << chained << " create=" << result;
            if (!compatibility) {
                check(result == VK_ERROR_FEATURE_NOT_PRESENT, "default request unexpectedly accepted");
                std::cout << '\n';
                continue;
            }
            check(result == VK_SUCCESS, "compatibility request failed");
            VkQueryPoolCreateInfo qc{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qc.queryCount = 2;
            qc.queryType = VK_QUERY_TYPE_TIMESTAMP;
            VkQueryPool queries{};
            check(vkCreateQueryPool(dev, &qc, nullptr, &queries) == VK_SUCCESS, "timestamp failed");
            vkDestroyQueryPool(dev, queries, nullptr);
            qc.queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS;
            qc.pipelineStatistics = VK_QUERY_PIPELINE_STATISTIC_COMPUTE_SHADER_INVOCATIONS_BIT;
            check(vkCreateQueryPool(dev, &qc, nullptr, &queries) == VK_ERROR_FEATURE_NOT_PRESENT, "statistics exposed");
            std::cout << " timestamp=ok statistics=rejected\n";
            vkDestroyDevice(dev, nullptr);
        }
    }
    vkDestroyInstance(instance, nullptr);
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}

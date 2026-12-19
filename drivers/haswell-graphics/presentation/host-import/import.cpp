// SPDX-License-Identifier: BSD-2-Clause
#include "import.h"
#include "pool.hpp"
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
namespace {
constexpr auto host = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
struct Request {
    void *ptr;
    size_t length;
    bool imported;
};
std::mutex lock;
xe::ImportedRanges ranges;
thread_local Request request{};
} // namespace
size_t xeHostAlignment(VkPhysicalDevice gpu, PFN_vkEnumerateDeviceExtensionProperties list,
                       PFN_vkGetPhysicalDeviceProperties2 query) {
    uint32_t n = 0;
    if (!list || !query || list(gpu, nullptr, &n, nullptr) != VK_SUCCESS || !n || n > 4096)
        return 0;
    auto extensions =
        std::unique_ptr<VkExtensionProperties[]>(new (std::nothrow) VkExtensionProperties[n]);
    if (!extensions || list(gpu, nullptr, &n, extensions.get()) != VK_SUCCESS)
        return 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (strcmp(extensions[i].extensionName, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME))
            continue;
        VkPhysicalDeviceExternalMemoryHostPropertiesEXT p{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &p};
        query(gpu, &props);
        auto a = p.minImportedHostPointerAlignment;
        return a && !(a & (a - 1)) ? a : 0;
    }
    return 0;
}
int xeLinearImage(VkPhysicalDevice gpu, PFN_vkGetPhysicalDeviceImageFormatProperties2 query,
                  const VkImageCreateInfo *i) {
    if (!i || !query || !i->extent.width || !i->extent.height ||
        i->tiling != VK_IMAGE_TILING_LINEAR || i->imageType != VK_IMAGE_TYPE_2D ||
        i->samples != VK_SAMPLE_COUNT_1_BIT || i->arrayLayers != 1 || i->mipLevels != 1 ||
        i->extent.depth != 1)
        return 0;
    VkPhysicalDeviceExternalImageFormatInfo ext{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO, nullptr, host};
    VkPhysicalDeviceImageFormatInfo2 info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
                                          &ext,
                                          i->format,
                                          i->imageType,
                                          i->tiling,
                                          i->usage,
                                          i->flags};
    VkExternalImageFormatProperties out{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
    VkImageFormatProperties2 props{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, &out};
    if (query(gpu, &info, &props) != VK_SUCCESS)
        return 0;
    auto &p = out.externalMemoryProperties;
    return (p.compatibleHandleTypes & host) &&
           (p.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) &&
           !(p.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT) &&
           props.imageFormatProperties.maxExtent.width >= i->extent.width &&
           props.imageFormatProperties.maxExtent.height >= i->extent.height;
}
// The owner keeps the locked allocation alive across creation and all GPU work.
// Only an exact synchronous request on the same thread may use the import path.
int xeRequest(void *ptr, size_t n) {
    if (request.ptr || !ptr || !n || UINTPTR_MAX - reinterpret_cast<uintptr_t>(ptr) < n)
        return 0;
    std::lock_guard<std::mutex> guard(lock);
    if (!ranges.reserve(reinterpret_cast<uintptr_t>(ptr), n))
        return 0;
    request = {ptr, n, false};
    return 1;
}
int xeMatches(void *ptr, size_t n) {
    return ptr && request.ptr == ptr && request.length == n && !request.imported;
}
void xeImported(void *ptr, size_t n) {
    if (xeMatches(ptr, n))
        request.imported = true;
}
int xeFinish() {
    if (request.ptr && !request.imported)
        xeRetire(request.ptr, request.length);
    bool ok = request.imported;
    request = {};
    return ok;
}
void xeRetire(void *ptr, size_t bytes) {
    std::lock_guard<std::mutex> guard(lock);
    ranges.retire(reinterpret_cast<uintptr_t>(ptr), bytes);
}

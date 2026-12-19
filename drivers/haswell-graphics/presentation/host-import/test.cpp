// SPDX-License-Identifier: BSD-2-Clause
#include "import.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <thread>
static VkDeviceSize alignment;
static bool absent;
static VkResult enumerate(VkPhysicalDevice, const char *, uint32_t *n, VkExtensionProperties *p) {
    if (!p)
        *n = 1;
    else
        strcpy(p->extensionName, absent ? "other" : VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
    return VK_SUCCESS;
}
static void props(VkPhysicalDevice, VkPhysicalDeviceProperties2 *p) {
    static_cast<VkPhysicalDeviceExternalMemoryHostPropertiesEXT *>(p->pNext)
        ->minImportedHostPointerAlignment = alignment;
}
static bool dedicated;
static VkResult image(VkPhysicalDevice, const VkPhysicalDeviceImageFormatInfo2 *p,
                      VkImageFormatProperties2 *r) {
    const auto host = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
    assert(static_cast<const VkPhysicalDeviceExternalImageFormatInfo *>(p->pNext)->handleType ==
           host);
    auto &o = static_cast<VkExternalImageFormatProperties *>(r->pNext)->externalMemoryProperties;
    o.compatibleHandleTypes = host;
    o.externalMemoryFeatures = VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT;
    if (dedicated)
        o.externalMemoryFeatures |= VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT;
    r->imageFormatProperties.maxExtent = {640, 1600, 1};
    return VK_SUCCESS;
}
int main() {
    alignas(4096) char x[4096];
    assert(!xeRequest(nullptr, sizeof x) && !xeRequest(x, 0) && !xeRequest(x, SIZE_MAX));
    assert(xeRequest(x, sizeof x) && !xeRequest(x, sizeof x) && !xeMatches(x, 100));
    std::thread other([&] {
        assert(!xeMatches(x, sizeof x));
        xeImported(x, sizeof x);
    });
    other.join();
    assert(!xeFinish());
    assert(xeRequest(x, sizeof x));
    xeImported(x, sizeof x);
    assert(!xeMatches(x, sizeof x) && xeFinish() && !xeFinish());
    xeRetire(x, sizeof x);
    assert(!xeRequest(x + 1, 4096));
    assert(!xeRequest(x, 4095));
    alignas(4096) static char regions[6][16384000];
    for (unsigned i = 0; i < 4; i++) {
        assert(xeRequest(regions[i], sizeof regions[i]));
        xeImported(regions[i], sizeof regions[i]);
        assert(xeFinish());
    }
    assert(!xeRequest(regions[4], sizeof regions[4]));
    xeRetire(regions[0], 4096);
    assert(!xeRequest(regions[4], sizeof regions[4]));
    xeRetire(regions[0], sizeof regions[0]);
    assert(!xeRequest(regions[2] + 4096, 4096));
    assert(xeRequest(regions[4], sizeof regions[4]));
    assert(!xeFinish());
    assert(xeRequest(regions[5], sizeof regions[5]));
    assert(!xeFinish());
    for (unsigned i = 1; i < 4; i++)
        xeRetire(regions[i], sizeof regions[i]);
    assert(!xeRequest(regions[0], 4096 * 4097));
    puts(
        "PASS four direct targets, fifth rejected, rollback, overlapping address and range limits");
    alignment = 4096;
    assert(xeHostAlignment(nullptr, enumerate, props) == 4096);
    absent = true;
    assert(!xeHostAlignment(nullptr, enumerate, props));
    absent = false;
    alignment = 5;
    assert(!xeHostAlignment(nullptr, enumerate, props));
    VkImageCreateInfo i{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    i.tiling = VK_IMAGE_TILING_LINEAR;
    i.imageType = VK_IMAGE_TYPE_2D;
    i.extent = {640, 1600, 1};
    i.samples = VK_SAMPLE_COUNT_1_BIT;
    i.arrayLayers = i.mipLevels = 1;
    assert(xeLinearImage(nullptr, image, &i));
    dedicated = true;
    assert(!xeLinearImage(nullptr, image, &i));
    dedicated = false;
    i.extent.width++;
    assert(!xeLinearImage(nullptr, image, &i));
    i.extent.width--;
    i.extent.width = 0;
    assert(!xeLinearImage(nullptr, image, &i));
    i.extent.width = 640;
    i.tiling = VK_IMAGE_TILING_OPTIMAL;
    assert(!xeLinearImage(nullptr, image, &i));
    puts("PASS import scope, thread, completion, capability, alignment, layout and bounds");
}

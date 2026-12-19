// SPDX-License-Identifier: MIT
// Explicit, single-device Windows compatibility layer for two pinned games.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>
#include "lm8.h"
#include "lm10.h"
#include "proof8.h"
#include "proof10.h"
#include "miss.h"
#include "hit.h"
#include "asvgf_taau.h"
#include "asvgf_temporal.h"
#include "asvgf_atrous.h"
#include "asvgf_gradient_atrous.h"
#include "asvgf_gradient_img.h"
#include "asvgf_lf.h"
#include "bloom_blur.h"
#include "bloom_composite.h"
#include "bloom_downscale.h"
#include "checkerboard_interleave.h"
#include "tone_mapping_apply.h"
#include "tone_mapping_histogram.h"

namespace {
std::mutex state, output;
void record(const char *fmt, ...) {
    std::lock_guard<std::mutex> guard(output);
    const char *file = std::getenv("COMMAND_PASCAL_LOG");
    if (!file)
        return;
    if (FILE *f = std::fopen(file, "a")) {
        va_list ap;
        va_start(ap, fmt);
        std::vfprintf(f, fmt, ap);
        va_end(ap);
        std::fputc('\n', f);
        std::fclose(f);
    }
}
PFN_vkGetInstanceProcAddr gi;
PFN_vkGetDeviceProcAddr gd;
VkInstance instance;
VkPhysicalDevice card;
VkDevice device;
bool vkquake = false;
bool q2post = false;
std::unordered_map<VkPipeline, unsigned> postPipelines;
std::atomic_uint64_t postCalls{};
bool translate = false;
bool proof = false;
VkBuffer counter{};
VkDeviceMemory counterMemory{};
uint32_t *counts{};
constexpr auto compute = VK_PIPELINE_BIND_POINT_COMPUTE;
constexpr auto ray = VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR;
constexpr auto rg = VK_SHADER_STAGE_RAYGEN_BIT_KHR;
constexpr auto stage = VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR;
#define INST(fn) reinterpret_cast<PFN_vk##fn>(gi(instance, "vk" #fn))
#define DEV(fn) reinterpret_cast<PFN_vk##fn>(gd(device, "vk" #fn))
#define PROC(fn) VKAPI_ATTR auto VKAPI_CALL fn
struct Record {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    VkStridedDeviceAddressRegionKHR gen{}, miss{}, hit{};
    const char *name{};
};
std::unordered_map<VkShaderModule, const char *> modules;
std::unordered_map<VkPipeline, Record> tables;
std::unordered_map<VkCommandBuffer, VkPipeline> current;
std::atomic_uint64_t traces{}, shadowCalls{}, builds{}, presents{}, submits{};
template <class T> T *chain(const void *p, VkStructureType type) {
    for (auto *h = (VkBaseOutStructure *)p; h; h = h->pNext)
        if (h->sType == type)
            return reinterpret_cast<T *>(h);
    return nullptr;
}
template <class T> T *linkInfo(const void *p, VkStructureType type) {
    for (auto *h = (VkBaseOutStructure *)p; h; h = h->pNext)
        if (h->sType == type && reinterpret_cast<T *>(h)->function == VK_LAYER_LINK_INFO)
            return reinterpret_cast<T *>(h);
    return nullptr;
}
PROC(CreateInstance)(const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *alloc, VkInstance *out)
    ->VkResult {
    auto *link =
        linkInfo<VkLayerInstanceCreateInfo>(ci->pNext, VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO);
    if (!link || !link->u.pLayerInfo || instance)
        return VK_ERROR_INITIALIZATION_FAILED;
    gi = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;
    const char *app = ci->pApplicationInfo ? ci->pApplicationInfo->pApplicationName : nullptr;
    const char *opt = std::getenv("COMMAND_PASCAL_PROFILE");
    vkquake = app && !std::strcmp(app, "vkQuake") && opt && !std::strcmp(opt, "vkquake-1.38");
    q2post = app && !std::strcmp(app, "quake 2 pathtracing") && opt && !std::strcmp(opt, "q2rtx-1.8.1");
    const char *check = std::getenv("COMMAND_PASCAL_PROOF");
    proof = vkquake && check && !std::strcmp(check, "1");
    record("app=%s profile=%s", app ? app : "unknown",
           vkquake  ? "vkquake-1.38"
           : q2post ? "q2rtx-1.8.1"
                    : "native");
    VkResult r = INST(CreateInstance)(ci, alloc, out);
    if (r == VK_SUCCESS)
        instance = *out;
    return r;
}
PROC(DestroyInstance)(VkInstance i, const VkAllocationCallbacks *alloc)->void {
    INST(DestroyInstance)(i, alloc);
    instance = nullptr;
}
bool isTarget(VkPhysicalDevice gpu) {
    VkPhysicalDeviceProperties p;
    INST(GetPhysicalDeviceProperties)(gpu, &p);
#ifdef COMMAND_LVP_REPLAY
    return q2post && p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU &&
           !std::strncmp(p.deviceName, "llvmpipe", 8);
#else
    return p.vendorID == 0x10de && p.deviceID == 0x1b82 && std::strstr(p.deviceName, "GTX 1070 Ti");
#endif
}
PROC(EnumerateDeviceExtensionProperties)(VkPhysicalDevice gpu, const char *layer, uint32_t *count,
                                         VkExtensionProperties *out)
    ->VkResult {
    auto next = INST(EnumerateDeviceExtensionProperties);
    if (!vkquake || layer || !isTarget(gpu))
        return next(gpu, layer, count, out);
    uint32_t n = 0;
    auto r = next(gpu, nullptr, &n, nullptr);
    if (r != VK_SUCCESS)
        return r;
    std::vector<VkExtensionProperties> list(n);
    r = next(gpu, nullptr, &n, list.data());
    if (r != VK_SUCCESS)
        return r;
    auto has = [&](const char *name) {
        return std::any_of(list.begin(), list.end(),
                           [&](const auto &e) { return !std::strcmp(e.extensionName, name); });
    };
    if (has(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME) &&
        has(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) && !has(VK_KHR_RAY_QUERY_EXTENSION_NAME)) {
        list.push_back({VK_KHR_RAY_QUERY_EXTENSION_NAME, VK_KHR_RAY_QUERY_SPEC_VERSION});
        if (out)
            record("adapter=inline-to-pipeline extensions=%zu", list.size());
    }
    uint32_t size = static_cast<uint32_t>(list.size());
    if (!out) {
        *count = size;
        return VK_SUCCESS;
    }
    *count = std::min(*count, size);
    std::copy_n(list.data(), *count, out);
    return *count < size ? VK_INCOMPLETE : VK_SUCCESS;
}
PROC(GetPhysicalDeviceFeatures2)(VkPhysicalDevice gpu, VkPhysicalDeviceFeatures2 *f)->void {
    INST(GetPhysicalDeviceFeatures2)(gpu, f);
    auto *query = chain<VkPhysicalDeviceRayQueryFeaturesKHR>(
        f->pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR);
    if (vkquake && query && isTarget(gpu)) {
        VkPhysicalDeviceRayTracingPipelineFeaturesKHR rt{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR};
        VkPhysicalDeviceFeatures2 probe{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &rt};
        INST(GetPhysicalDeviceFeatures2)(gpu, &probe);
        query->rayQuery = rt.rayTracingPipeline;
        record("profile_query_available=%d", query->rayQuery);
    }
}
// Copy the prefix of vkQuake's feature chain up to the query feature. The
// loader owns its link records. Never alter application feature structures.
struct FeatureChain {
    alignas(std::max_align_t) unsigned char blocks[32][512]{};
    VkPhysicalDeviceRayTracingPipelineFeaturesKHR rt{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR};
    bool replace(VkDeviceCreateInfo &ci) {
        const void **dst = &ci.pNext;
        unsigned i = 0;
        for (auto *p = (const VkBaseInStructure *)ci.pNext; p; p = p->pNext) {
            if (p->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR) {
                rt.rayTracingPipeline = VK_TRUE;
                rt.pNext = const_cast<VkBaseInStructure *>(p->pNext);
                *dst = &rt;
                return true;
            }
            size_t size = 0;
            switch (p->sType) {
            case VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO:
                size = sizeof(VkLayerDeviceCreateInfo);
                break;
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2:
                size = sizeof(VkPhysicalDeviceFeatures2);
                break;
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR:
                size = sizeof(VkPhysicalDevicePresentIdFeaturesKHR);
                break;
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR:
                size = sizeof(VkPhysicalDevicePresentWaitFeaturesKHR);
                break;
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES:
                size = sizeof(VkPhysicalDeviceDescriptorIndexingFeatures);
                break;
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES:
                size = sizeof(VkPhysicalDeviceSubgroupSizeControlFeatures);
                break;
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES:
                size = sizeof(VkPhysicalDeviceShaderFloat16Int8Features);
                break;
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES:
                size = sizeof(VkPhysicalDeviceBufferDeviceAddressFeatures);
                break;
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR:
                size = sizeof(VkPhysicalDeviceAccelerationStructureFeaturesKHR);
                break;
            default:
                record("unsupported_feature=%u", p->sType);
                return false;
            }
            if (i == 32 || size > sizeof(blocks[0]))
                return false;
            auto *b = blocks[i++];
            std::memcpy(b, p, size);
            *dst = b;
            dst = &reinterpret_cast<VkDeviceCreateInfo *>(b)->pNext;
        }
        return false;
    }
};
PROC(CreateDevice)(VkPhysicalDevice gpu, const VkDeviceCreateInfo *create,
                   const VkAllocationCallbacks *alloc, VkDevice *out)
    ->VkResult {
    auto *link =
        linkInfo<VkLayerDeviceCreateInfo>(create->pNext, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    if (!link || !link->u.pLayerInfo || device || !isTarget(gpu))
        return VK_ERROR_INITIALIZATION_FAILED;
    auto next = reinterpret_cast<PFN_vkCreateDevice>(
        link->u.pLayerInfo->pfnNextGetInstanceProcAddr(instance, "vkCreateDevice"));
    gd = link->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;
    VkPhysicalDeviceProperties props;
    INST(GetPhysicalDeviceProperties)(gpu, &props);
    record("device=%s pci=%04x:%04x", props.deviceName, props.vendorID, props.deviceID);
    VkDeviceCreateInfo ci = *create;
    FeatureChain features;
    std::vector<const char *> names;
    if (vkquake) {
        for (uint32_t i = 0; i < ci.enabledExtensionCount; ++i) {
            auto name = ci.ppEnabledExtensionNames[i];
            if (!std::strcmp(name, VK_KHR_RAY_QUERY_EXTENSION_NAME)) {
                name = VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME;
                translate = true;
            }
            if (std::none_of(names.begin(), names.end(), [&](auto n) { return !std::strcmp(n, name); }))
                names.push_back(name);
        }
        if (!translate || !features.replace(ci))
            return VK_ERROR_FEATURE_NOT_PRESENT;
        ci.ppEnabledExtensionNames = names.data();
        ci.enabledExtensionCount = static_cast<uint32_t>(names.size());
    }
    VkResult r = next(gpu, &ci, alloc, out);
    record("create_device=%d translation=%u", r, unsigned(translate));
    if (r == VK_SUCCESS) {
        device = *out;
        card = gpu;
    }
    return r;
}

struct Module {
    const uint32_t *data;
    size_t length;
    const char *name;
};
#define MODULE(n)                                                                                          \
    Module { rt_##n, sizeof(rt_##n), #n }
Module classify(const VkShaderModuleCreateInfo &ci) {
    const uint32_t *p = ci.pCode;
    size_t size = ci.codeSize / 4;
    if (size < 5 || p[0] != 0x07230203)
        return {};
    bool query = false, light = false, ten = false;
    for (size_t i = 5; i < size;) {
        unsigned n = p[i] >> 16, op = p[i] & 0xffff;
        if (!n || n > size - i)
            return {};
        if (op == 17 && n == 2 && p[i + 1] == 4472)
            query = true; // RayQueryKHR
        if (op == 71 && n == 4 && p[i + 2] == 33 && p[i + 3] == 9)
            light = true; // Binding
        if (op == 25 && n >= 9 && p[i + 8] == 11)
            ten = true; // Rgb10A2
        i += n;
    }
    if (!query && !q2post)
        return {};
    uint64_t hash = 14695981039346656037ull;
    for (size_t i = 0; i < size; i++)
        hash = (hash ^ p[i]) * 1099511628211ull;
    if (q2post) {
        // Exact SPIR-V pairs from the upstream 1.8.1 release.
        if (ci.codeSize == 55324 && hash == 0x57beafce61d86d98ULL)
            return MODULE(asvgf_taau);
        if (ci.codeSize == 63816 && hash == 0xe9a5e4ab87ee60f7ULL)
            return MODULE(asvgf_temporal);
        if (ci.codeSize == 68052 && hash == 0x8980044f97d12081ULL)
            return MODULE(asvgf_atrous);
        if (ci.codeSize == 33332 && hash == 0x52550a9d35ed542aULL)
            return MODULE(asvgf_gradient_atrous);
        if (ci.codeSize == 35016 && hash == 0xa6aef113e297a99aULL)
            return MODULE(asvgf_gradient_img);
        if (ci.codeSize == 40832 && hash == 0xe3caef463247b8afULL)
            return MODULE(asvgf_lf);
        if (ci.codeSize == 33516 && hash == 0xda49f80103fd3a16ULL)
            return MODULE(bloom_blur);
        if (ci.codeSize == 29164 && hash == 0xdbe0ac9b690fe776ULL)
            return MODULE(bloom_composite);
        if (ci.codeSize == 28844 && hash == 0x54ee42756a875e36ULL)
            return MODULE(bloom_downscale);
        if (ci.codeSize == 33288 && hash == 0xb3ed1483cc6bf182ULL)
            return MODULE(checkerboard_interleave);
        if (ci.codeSize == 49760 && hash == 0x6e5086426208dbe4ULL)
            return MODULE(tone_mapping_apply);
        if (ci.codeSize == 36384 && hash == 0x72b778fc406865ULL)
            return MODULE(tone_mapping_histogram);
        return {};
    }
    record("query_shader bytes=%zu hash=%016llx light=%d ten=%d", ci.codeSize, hash, int(light), int(ten));
    // The Windows release omits the debug shader. Fail closed if a new
    // version changes the two SPIR-V modules or introduces another query.
    if (light && ten && ci.codeSize == 19032 && hash == 0x6e17d984250ed03aULL)
        return proof ? MODULE(proof10) : MODULE(lm10);
    if (light && !ten && ci.codeSize == 19024 && hash == 0x4df9f2b3216864bfULL)
        return proof ? MODULE(proof8) : MODULE(lm8);
    return Module{nullptr, 0, "unsupported"};
}
PROC(CreateShaderModule)(VkDevice d, const VkShaderModuleCreateInfo *p, const VkAllocationCallbacks *a,
                         VkShaderModule *out)
    ->VkResult {
    auto m = translate || q2post ? classify(*p) : Module{};
    if (!m.data && m.name)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    if (!m.data)
        return DEV(CreateShaderModule)(d, p, a, out);
    auto ci = *p;
    ci.pCode = m.data;
    ci.codeSize = m.length;
    auto r = DEV(CreateShaderModule)(d, &ci, a, out);
    if (r == VK_SUCCESS) {
        std::lock_guard<std::mutex> lock(state);
        modules[*out] = m.name;
        if (q2post)
            record("post_kernel=%s", m.name);
    }
    return r;
}
PROC(DestroyShaderModule)(VkDevice d, VkShaderModule shader, const VkAllocationCallbacks *a)->void {
    if (translate || q2post) {
        std::lock_guard<std::mutex> lock(state);
        modules.erase(shader);
    }
    DEV(DestroyShaderModule)(d, shader, a);
}
void release(Record &s) {
    if (s.buffer)
        DEV(DestroyBuffer)(device, s.buffer, nullptr);
    if (s.memory)
        DEV(FreeMemory)(device, s.memory, nullptr);
    s = {};
}
VkResult prepareCounters() {
    std::lock_guard<std::mutex> guard(state);
    if (counts)
        return VK_SUCCESS;
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size = 8;
    ci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VkResult r = DEV(CreateBuffer)(device, &ci, nullptr, &counter);
    if (r != VK_SUCCESS)
        return r;
    VkMemoryRequirements req;
    DEV(GetBufferMemoryRequirements)(device, counter, &req);
    VkPhysicalDeviceMemoryProperties mp;
    INST(GetPhysicalDeviceMemoryProperties)(card, &mp);
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize = req.size;
    unsigned i = 0;
    const unsigned host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (; i < mp.memoryTypeCount; ++i)
        if ((req.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & host) == host)
            break;
    if (i == mp.memoryTypeCount)
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    alloc.memoryTypeIndex = i;
    r = DEV(AllocateMemory)(device, &alloc, nullptr, &counterMemory);
    if (r != VK_SUCCESS)
        return r;
    r = DEV(BindBufferMemory)(device, counter, counterMemory, 0);
    if (r != VK_SUCCESS)
        return r;
    void *p = nullptr;
    r = DEV(MapMemory)(device, counterMemory, 0, VK_WHOLE_SIZE, 0, &p);
    if (r != VK_SUCCESS)
        return r;
    counts = static_cast<uint32_t *>(p);
    counts[0] = counts[1] = 0;
    return VK_SUCCESS;
}
VkResult makeTable(VkPipeline pipeline, Record &s) {
    VkPhysicalDeviceRayTracingPipelinePropertiesKHR rt{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &rt};
    INST(GetPhysicalDeviceProperties2)(card, &p);
    const uint32_t align = rt.shaderGroupBaseAlignment;
    const uint32_t h = rt.shaderGroupHandleSize;
    if (!align || !h || h > align || !rt.shaderGroupHandleAlignment ||
        align % rt.shaderGroupHandleAlignment)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    std::vector<uint8_t> handles(3 * h);
    auto r =
        DEV(GetRayTracingShaderGroupHandlesKHR)(device, pipeline, 0, 3, handles.size(), handles.data());
    if (r != VK_SUCCESS)
        return r;
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size = 4 * align;
    ci.usage = VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    r = DEV(CreateBuffer)(device, &ci, nullptr, &s.buffer);
    if (r != VK_SUCCESS)
        return r;
    VkMemoryRequirements req;
    DEV(GetBufferMemoryRequirements)(device, s.buffer, &req);
    VkPhysicalDeviceMemoryProperties mp;
    INST(GetPhysicalDeviceMemoryProperties)(card, &mp);
    VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
    flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &flags};
    alloc.allocationSize = req.size;
    const unsigned host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    unsigned i = 0;
    for (; i < mp.memoryTypeCount; i++)
        if ((req.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & host) == host)
            break;
    if (i == mp.memoryTypeCount)
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    alloc.memoryTypeIndex = i;
    r = DEV(AllocateMemory)(device, &alloc, nullptr, &s.memory);
    if (r != VK_SUCCESS)
        return r;
    r = DEV(BindBufferMemory)(device, s.buffer, s.memory, 0);
    if (r != VK_SUCCESS)
        return r;
    VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    info.buffer = s.buffer;
    const auto base = DEV(GetBufferDeviceAddressKHR)(device, &info);
    if (!base)
        return VK_ERROR_INITIALIZATION_FAILED;
    const auto offset = (align - base % align) % align;
    void *mapped = nullptr;
    r = DEV(MapMemory)(device, s.memory, 0, VK_WHOLE_SIZE, 0, &mapped);
    if (r != VK_SUCCESS)
        return r;
    for (i = 0; i < 3; ++i)
        std::memcpy(static_cast<uint8_t *>(mapped) + offset + i * align, handles.data() + i * h, h);
    DEV(UnmapMemory)(device, s.memory);
    s.gen = {base + offset, align, align};
    s.miss = {base + offset + align, align, align};
    s.hit = {base + offset + 2 * align, align, align};
    return VK_SUCCESS;
}
PROC(CreateComputePipelines)(VkDevice d, VkPipelineCache cache, uint32_t count,
                             const VkComputePipelineCreateInfo *p, const VkAllocationCallbacks *a,
                             VkPipeline *out)
    ->VkResult {
    if (q2post) {
        auto rc = DEV(CreateComputePipelines)(d, cache, count, p, a, out);
        std::lock_guard<std::mutex> lock(state);
        for (uint32_t i = 0; i < count; i++) {
            auto it = modules.find(p[i].stage.module);
            if (out[i] && it != modules.end())
                postPipelines[out[i]] = std::strcmp(it->second, "asvgf_temporal") == 0 ? 5 : 2;
        }
        return rc;
    }
    const char *name = nullptr;
    if (translate) {
        std::lock_guard<std::mutex> lock(state);
        for (unsigned i = 0; i < count; i++) {
            auto it = modules.find(p[i].stage.module);
            if (it != modules.end())
                name = it->second;
        }
    }
    if (!name)
        return DEV(CreateComputePipelines)(d, cache, count, p, a, out);
    if (count != 1) {
        std::fill_n(out, count, VK_NULL_HANDLE);
        return VK_ERROR_FEATURE_NOT_PRESENT;
    }
    *out = VK_NULL_HANDLE;
    VkPipelineShaderStageCreateInfo shaders[3]{};
    shaders[0] = p->stage;
    shaders[0].stage = rg;
    VkRayTracingShaderGroupCreateInfoKHR groups[3]{};
    for (unsigned i = 0; i < 3; ++i) {
        auto &g = groups[i];
        g.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
        g.type = i == 2 ? VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR
                        : VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
        g.generalShader = i == 2 ? VK_SHADER_UNUSED_KHR : i;
        g.closestHitShader = i == 2 ? i : VK_SHADER_UNUSED_KHR;
        g.anyHitShader = g.intersectionShader = VK_SHADER_UNUSED_KHR;
    }
    VkResult r = VK_SUCCESS;
    for (unsigned i = 1; i < 3; ++i) {
        auto m = i == 1 ? MODULE(miss) : MODULE(hit);
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        ci.codeSize = m.length;
        ci.pCode = m.data;
        auto &sh = shaders[i];
        sh.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        sh.stage = i == 1 ? VK_SHADER_STAGE_MISS_BIT_KHR : VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;
        sh.pName = "main";
        r = DEV(CreateShaderModule)(d, &ci, nullptr, &sh.module);
        if (r != VK_SUCCESS)
            break;
    }
    if (r == VK_SUCCESS) {
        VkRayTracingPipelineCreateInfoKHR ci{VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR};
        ci.stageCount = ci.groupCount = 3;
        ci.pStages = shaders;
        ci.pGroups = groups;
        ci.layout = p->layout;
        ci.maxPipelineRayRecursionDepth = 1;
        r = DEV(CreateRayTracingPipelinesKHR)(d, VK_NULL_HANDLE, cache, 1, &ci, a, out);
    }
    for (unsigned i = 1; i < 3; i++)
        if (shaders[i].module)
            DEV(DestroyShaderModule)(d, shaders[i].module, nullptr);
    if (r == VK_SUCCESS) {
        Record s{};
        s.name = name;
        r = makeTable(*out, s);
        if (r == VK_SUCCESS) {
            std::lock_guard<std::mutex> lock(state);
            tables.emplace(*out, s);
        } else {
            release(s);
            DEV(DestroyPipeline)(d, *out, a);
            *out = VK_NULL_HANDLE;
        }
    }
    record("pipeline=%s result=%d", name, r);
    return r;
}
PROC(DestroyPipeline)(VkDevice d, VkPipeline pipeline, const VkAllocationCallbacks *a)->void {
    Record s;
    if (q2post) {
        std::lock_guard<std::mutex> lock(state);
        postPipelines.erase(pipeline);
    }
    if (translate) {
        std::lock_guard<std::mutex> lock(state);
        auto it = tables.find(pipeline);
        if (it != tables.end()) {
            s = it->second;
            tables.erase(it);
        }
    }
    release(s);
    DEV(DestroyPipeline)(d, pipeline, a);
}
PROC(CreateDescriptorSetLayout)(VkDevice d, const VkDescriptorSetLayoutCreateInfo *p,
                                const VkAllocationCallbacks *a, VkDescriptorSetLayout *out)
    ->VkResult {
    if (!translate || !p->bindingCount)
        return DEV(CreateDescriptorSetLayout)(d, p, a, out);
    auto info = *p;
    std::vector<VkDescriptorSetLayoutBinding> b(p->pBindings, p->pBindings + p->bindingCount);
    for (auto &e : b)
        if (e.stageFlags & VK_SHADER_STAGE_COMPUTE_BIT)
            e.stageFlags |= rg;
    if (proof && (p->flags & VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR) && b.size() == 1 &&
        b[0].descriptorType == VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR) {
        const auto r = prepareCounters();
        if (r != VK_SUCCESS)
            return r;
        b.push_back({1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, rg, nullptr});
        info.bindingCount = 2;
    }
    info.pBindings = b.data();
    return DEV(CreateDescriptorSetLayout)(d, &info, a, out);
}
VkShaderStageFlags pushFlags(VkShaderStageFlags f) {
    return translate && (f & VK_SHADER_STAGE_COMPUTE_BIT) ? f | rg : f;
}
PROC(CreatePipelineLayout)(VkDevice d, const VkPipelineLayoutCreateInfo *p, const VkAllocationCallbacks *a,
                           VkPipelineLayout *out)
    ->VkResult {
    if (!translate || !p->pushConstantRangeCount)
        return DEV(CreatePipelineLayout)(d, p, a, out);
    auto info = *p;
    std::vector<VkPushConstantRange> ranges(p->pPushConstantRanges,
                                            p->pPushConstantRanges + p->pushConstantRangeCount);
    for (auto &r : ranges)
        r.stageFlags = pushFlags(r.stageFlags);
    info.pPushConstantRanges = ranges.data();
    return DEV(CreatePipelineLayout)(d, &info, a, out);
}

Record active(VkCommandBuffer cb) {
    if (!translate)
        return {};
    std::lock_guard<std::mutex> lock(state);
    auto found = current.find(cb);
    if (found == current.end())
        return {};
    auto table = tables.find(found->second);
    return table == tables.end() ? Record{} : table->second;
}
PROC(BeginCommandBuffer)(VkCommandBuffer cb, const VkCommandBufferBeginInfo *begin)->VkResult {
    if (translate || q2post) {
        std::lock_guard<std::mutex> lock(state);
        current.erase(cb);
    }
    return DEV(BeginCommandBuffer)(cb, begin);
}
PROC(CmdBindPipeline)(VkCommandBuffer cb, VkPipelineBindPoint point, VkPipeline p)->void {
    if (q2post && point == compute) {
        std::lock_guard<std::mutex> lock(state);
        if (postPipelines.count(p))
            current[cb] = p;
        else
            current.erase(cb);
    }
    if (translate && point == compute) {
        std::lock_guard<std::mutex> lock(state);
        if (tables.count(p)) {
            current[cb] = p;
            point = ray;
        } else
            current.erase(cb);
    }
    DEV(CmdBindPipeline)(cb, point, p);
}
PROC(CmdBindDescriptorSets)(VkCommandBuffer cb, VkPipelineBindPoint point, VkPipelineLayout l,
                            uint32_t first, uint32_t n, const VkDescriptorSet *sets, uint32_t no,
                            const uint32_t *offsets)
    ->void {
    if (point == compute && active(cb).buffer)
        point = ray;
    DEV(CmdBindDescriptorSets)(cb, point, l, first, n, sets, no, offsets);
}
PROC(CmdPushDescriptorSetKHR)(VkCommandBuffer cb, VkPipelineBindPoint point, VkPipelineLayout l,
                              uint32_t set, uint32_t n, const VkWriteDescriptorSet *writes)
    ->void {
    if (point == compute && active(cb).buffer)
        point = ray;
    if (proof && point == ray && set == 1 && n == 1 &&
        writes[0].descriptorType == VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR) {
        VkWriteDescriptorSet pair[2] = {writes[0], {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
        VkDescriptorBufferInfo buf{counter, 0, 8};
        pair[1].dstBinding = 1;
        pair[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        pair[1].descriptorCount = 1;
        pair[1].pBufferInfo = &buf;
        DEV(CmdPushDescriptorSetKHR)(cb, point, l, set, 2, pair);
    } else
        DEV(CmdPushDescriptorSetKHR)(cb, point, l, set, n, writes);
}
PROC(CmdPushConstants)(VkCommandBuffer cb, VkPipelineLayout l, VkShaderStageFlags f, uint32_t off,
                       uint32_t size, const void *p)
    ->void {
    DEV(CmdPushConstants)(cb, l, pushFlags(f), off, size, p);
}
VkPipelineStageFlags includeRT(VkPipelineStageFlags mask) {
    return translate && (mask & VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT) ? mask | stage : mask;
}
PROC(CmdPipelineBarrier)(VkCommandBuffer cb, VkPipelineStageFlags src, VkPipelineStageFlags dst,
                         VkDependencyFlags flags, uint32_t nm, const VkMemoryBarrier *m, uint32_t nb,
                         const VkBufferMemoryBarrier *b, uint32_t ni, const VkImageMemoryBarrier *im)
    ->void {
    DEV(CmdPipelineBarrier)(cb, includeRT(src), includeRT(dst), flags, nm, m, nb, b, ni, im);
}
PROC(CmdBuildAccelerationStructuresKHR)(VkCommandBuffer cb, uint32_t n,
                                        const VkAccelerationStructureBuildGeometryInfoKHR *info,
                                        const VkAccelerationStructureBuildRangeInfoKHR *const *ranges)
    ->void {
    DEV(CmdBuildAccelerationStructuresKHR)(cb, n, info, ranges);
    builds += n;
}
PROC(CmdTraceRaysKHR)(VkCommandBuffer cb, const VkStridedDeviceAddressRegionKHR *r,
                      const VkStridedDeviceAddressRegionKHR *m, const VkStridedDeviceAddressRegionKHR *h,
                      const VkStridedDeviceAddressRegionKHR *c, uint32_t x, uint32_t y, uint32_t z)
    ->void {
    DEV(CmdTraceRaysKHR)(cb, r, m, h, c, x, y, z);
    if (++traces == 1)
        record("first_vkCmdTraceRaysKHR=%ux%ux%u", x, y, z);
}
PROC(CmdDispatch)(VkCommandBuffer cb, uint32_t x, uint32_t y, uint32_t z)->void {
    if (q2post) {
        // Transform exactly the grid covered by the original dispatch.
        unsigned factor = 1;
        {
            std::lock_guard<std::mutex> lock(state);
            auto found = current.find(cb);
            if (found != current.end()) {
                auto pipeline = postPipelines.find(found->second);
                if (pipeline != postPipelines.end())
                    factor = pipeline->second;
            }
        }
        if (factor != 1)
            ++postCalls;
        DEV(CmdDispatch)(cb, x * factor, y * factor, z);
        return;
    }
    const auto s = active(cb);
    if (!s.buffer) {
        DEV(CmdDispatch)(cb, x, y, z);
        return;
    }
    const VkStridedDeviceAddressRegionKHR empty{};
    CmdTraceRaysKHR(cb, &s.gen, &s.miss, &s.hit, &empty, x * 8, y * 8, z);
    ++shadowCalls;
    if (proof) {
        VkMemoryBarrier sync{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        sync.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        sync.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        DEV(CmdPipelineBarrier)(cb, stage, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &sync, 0, nullptr, 0, nullptr);
    }
}
PROC(QueueSubmit)(VkQueue q, uint32_t n, const VkSubmitInfo *p, VkFence f)->VkResult {
    auto r = DEV(QueueSubmit)(q, n, p, f);
    if (r == VK_SUCCESS)
        ++submits;
    else
        record("submit_error=%d", r);
    return r;
}
PROC(QueuePresentKHR)(VkQueue q, const VkPresentInfoKHR *p)->VkResult {
    auto r = DEV(QueuePresentKHR)(q, p);
    if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) {
        auto n = ++presents;
        if (n == 1 || n % 32 == 0) {
            if (proof && counts && DEV(DeviceWaitIdle)(device) == VK_SUCCESS)
                record("gpu frame=%llu rays=%u blocked=%u", n, counts[0], counts[1]);
            record("frames=%llu builds=%llu traces=%llu shadows=%llu submits=%llu", n, builds.load(),
                   traces.load(), shadowCalls.load(), submits.load());
        }
    } else
        record("present_error=%d", r);
    return r;
}
PROC(DestroyDevice)(VkDevice d, const VkAllocationCallbacks *a)->void {
    if (q2post)
        record("post_dispatches=%llu", postCalls.load());
    record("summary builds=%llu traces=%llu shadows=%llu submits=%llu presents=%llu", builds.load(),
           traces.load(), shadowCalls.load(), submits.load(), presents.load());
    if (counts)
        DEV(UnmapMemory)(device, counterMemory);
    if (counter)
        DEV(DestroyBuffer)(device, counter, nullptr);
    if (counterMemory)
        DEV(FreeMemory)(device, counterMemory, nullptr);
    counts = nullptr;
    counter = nullptr;
    counterMemory = nullptr;
    for (auto &entry : tables)
        release(entry.second);
    postPipelines.clear();
    tables.clear();
    modules.clear();
    current.clear();
    DEV(DestroyDevice)(d, a);
    device = nullptr;
    translate = false;
}
#define ROUTE(n)                                                                                           \
    if (!std::strcmp(name, "vk" #n))                                                                       \
    return reinterpret_cast<PFN_vkVoidFunction>(&n)
static PFN_vkVoidFunction route(const char *name) {
    ROUTE(DestroyDevice);
    ROUTE(CmdTraceRaysKHR);
    ROUTE(CmdBuildAccelerationStructuresKHR);
    ROUTE(QueueSubmit);
    ROUTE(QueuePresentKHR);
    if (q2post) {
        ROUTE(CreateShaderModule);
        ROUTE(DestroyShaderModule);
        ROUTE(CreateComputePipelines);
        ROUTE(DestroyPipeline);
        ROUTE(BeginCommandBuffer);
        ROUTE(CmdBindPipeline);
        ROUTE(CmdDispatch);
    }
    if (vkquake) {
        ROUTE(CreateShaderModule);
        ROUTE(DestroyShaderModule);
        ROUTE(CreateComputePipelines);
        ROUTE(DestroyPipeline);
        ROUTE(CreateDescriptorSetLayout);
        ROUTE(CreatePipelineLayout);
        ROUTE(BeginCommandBuffer);
        ROUTE(CmdBindPipeline);
        ROUTE(CmdBindDescriptorSets);
        ROUTE(CmdPushDescriptorSetKHR);
        ROUTE(CmdPushConstants);
        ROUTE(CmdPipelineBarrier);
        ROUTE(CmdDispatch);
    }
    return nullptr;
}
PROC(GetDeviceProcAddr)(VkDevice d, const char *name)->PFN_vkVoidFunction {
    ROUTE(GetDeviceProcAddr);
    if (auto f = route(name))
        return f;
    return gd ? gd(d, name) : nullptr;
}
PROC(GetInstanceProcAddr)(VkInstance i, const char *name)->PFN_vkVoidFunction {
    ROUTE(GetInstanceProcAddr);
    ROUTE(GetDeviceProcAddr);
    ROUTE(CreateInstance);
    ROUTE(DestroyInstance);
    ROUTE(CreateDevice);
    ROUTE(EnumerateDeviceExtensionProperties);
    ROUTE(GetPhysicalDeviceFeatures2);
    if (!std::strcmp(name, "vkGetPhysicalDeviceFeatures2KHR"))
        return reinterpret_cast<PFN_vkVoidFunction>(&GetPhysicalDeviceFeatures2);
    if (auto f = route(name))
        return f;
    return gi ? gi(i, name) : nullptr;
}
} // namespace
#ifdef _MSC_VER
#pragma comment(linker, "/export:vkNegotiateLoaderLayerInterfaceVersion")
#endif
#ifdef __MINGW32__
#define COMMAND_PUBLIC __declspec(dllexport)
#else
#define COMMAND_PUBLIC
#endif
extern "C" COMMAND_PUBLIC VKAPI_ATTR
    VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v) {
    if (v->loaderLayerInterfaceVersion < 2)
        return VK_ERROR_INITIALIZATION_FAILED;
    v->loaderLayerInterfaceVersion = 2;
    v->pfnGetInstanceProcAddr = GetInstanceProcAddr;
    v->pfnGetDeviceProcAddr = GetDeviceProcAddr;
    v->pfnGetPhysicalDeviceProcAddr = nullptr;
    return VK_SUCCESS;
}

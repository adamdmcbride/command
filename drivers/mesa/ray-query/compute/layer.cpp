// SPDX-License-Identifier: MIT
// Opt-in compute query layer. No game identification or shader signatures.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#if defined(__linux__) && defined(VK_EXT_zero_initialize_device_memory)
#define COMMAND_ZERO_MEMORY_EXT
#elif defined(COMMAND_DESCRIPTOR_PAGES)
#error "Descriptor pages require Linux Vulkan headers with the vkAllocateMemory interception path"
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <memory>
#include <map>
#include <unordered_map>
#include <vector>
#include "lower.h"
#include "present_timeline.h"
#ifdef COMMAND_DESCRIPTOR_PAGES
#include "page_layout.h"
#include "thermal_pacing.h"
#ifdef COMMAND_X11_PREVIEW
#include <xcb/xcb.h>
#ifdef COMMAND_X11_SHM
#include <dlfcn.h>
#include <sys/resource.h>
#include <ctime>
#include "preview_phase.h"
#include <xcb/shm.h>
#include <sys/mman.h>
#include <unistd.h>
#include "preview_pixels.h"
#endif
#include <vulkan/vulkan_xcb.h>
// Opaque Xlib types keep its preprocessor macros out of the layer.
struct _XDisplay;
using Display = _XDisplay;
using Window = unsigned long;
using VisualID = unsigned long;
#include <vulkan/vulkan_xlib.h>
extern "C" xcb_connection_t *XGetXCBConnection(Display *);
#endif
#include "spirv.h"
#include <chrono>
#include <thread>
#include <tuple>
#endif
#include "command_bvh.h"
#include "vk_dispatch_table.h"
#include <unordered_set>
#include <new>
#include <stdexcept>
#include "order.h"
#include "capture_pair.h"
#ifdef COMMAND_QUERY_RELAY
#include <thread>
#include "relay_io.h"
#endif
namespace {
std::mutex state, output;
#ifdef _WIN32
CapturePair capture;
#endif
void record(const char *fmt, ...) {
    std::lock_guard<std::mutex> guard(output);
    const char *file = std::getenv("COMMAND_QUERY_LOG");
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
VkInstance instance;
std::mutex objects;
constexpr VkDeviceSize addressTable=65536;
using Bindings=std::unordered_set<uint32_t>;
bool want(const char *key) {const char *p=std::getenv(key);return p&&!std::strcmp(p,"1");}
bool isTarget(VkPhysicalDevice gpu);
std::atomic_uint64_t modules{},dispatches{},builds{},topBuilds{},presents{},submits{},failures{},traces{};
struct Push {VkPipelineLayout layout;VkShaderStageFlags stages;uint32_t offset;std::vector<unsigned char> data;};
struct Context {bool historyBound{};VkPipeline compute{};std::vector<Push> pushes;
    std::unordered_set<VkDeviceAddress> buildScratch;
};
#ifdef COMMAND_QUERY_SNAPSHOT
#include "query_snapshot.h"
#endif
#ifdef COMMAND_QUERY_RELAY
struct QueryRelay;
#endif
#ifdef COMMAND_DESCRIPTOR_PAGES
struct PageDevice;
#endif
struct DeviceState {
    std::unique_ptr<PresentTimeline<VkSwapchainKHR>> timeline;
#ifdef COMMAND_DESCRIPTOR_PAGES
    std::shared_ptr<PageDevice> pages;
#endif
#ifdef COMMAND_QUERY_RELAY
    std::shared_ptr<QueryRelay> relay;
#endif
#ifdef COMMAND_QUERY_SNAPSHOT
    QuerySnapshot snapshot;
#endif
    PFN_vkGetDeviceProcAddr next{};
    VkPhysicalDevice card;
#ifdef COMMAND_ZERO_MEMORY_EXT
    bool clearMemory=false;
    std::atomic_uint cleared{0};
#endif
    VkDevice device;
    bool enabled=false,auxiliary=false,deviceBuild=false;
    bool observeQueries=false,skipStatistics=false,orderScratch=false;
    std::unordered_map<VkDescriptorSetLayout,Bindings> computeLayouts;
    std::unordered_map<VkDescriptorSet,Bindings> computeSets;
    vk_device_dispatch_table api{};
    VkBuffer counter{};
    VkDeviceMemory counterMemory{};
    uint32_t *counts{};
    VkDeviceAddress statsAddress{};
    VkDeviceAddress historyAddress{};
    bool temporal{};
    std::mutex historyLock;
    VkQueue producer{};
    bool historyFrozen{};
    std::unordered_set<VkShaderModule> shaders;
    // The dispatch-base flag is only known when a pipeline is assembled.
    // Keep source only for modules that move whole workgroups.
    std::unordered_map<VkShaderModule,std::vector<uint32_t>> groupSources;
    std::unordered_map<VkPipeline,uint32_t> pipelines;
    uint32_t nextPipeline=0, nextOther=0;
    std::unordered_map<VkPipeline,uint32_t> otherPipelines;
    std::unordered_map<VkShaderModule,size_t> moduleSizes;
    std::unordered_set<VkPipeline> loggedOther;
    std::unordered_map<VkCommandBuffer,Context> contexts;
};
// Vulkan dispatchable handles share their owning device's loader key.
// Registry entries live until vkDestroyDevice. Restore the caller on reentry.
std::mutex deviceLock;
std::unordered_map<void*,std::unique_ptr<DeviceState>> devices;
void *dispatchKey(const void *h) {
    void *key;
    std::memcpy(&key,h,sizeof(key));
    return key;
}
DeviceState *lookup(const void *h) {
    std::lock_guard<std::mutex> lock(deviceLock);
    auto it=devices.find(dispatchKey(h));
    return it==devices.end()?nullptr:it->second.get();
}
thread_local DeviceState *active=nullptr;
struct DeviceScope {
    DeviceState *before=active;
    explicit DeviceScope(DeviceState *owner){active=owner;}
    ~DeviceScope(){active=before;}
};
#define INST(fn) reinterpret_cast<PFN_vk##fn>(gi(instance, "vk" #fn))
#define DEV(fn) reinterpret_cast<PFN_vk##fn>(active->next(active->device, "vk" #fn))
#define PROC(fn) VKAPI_ATTR auto VKAPI_CALL fn
#include "profile.h"
#ifdef COMMAND_QUERY_RELAY
#include "relay.h"
#endif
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
#ifdef COMMAND_DESCRIPTOR_PAGES
    auto local=*ci;
    std::vector<const char*> extensions;
    if(want("COMMAND_QUERY_HEADLESS")){
        for(uint32_t i=0;i<ci->enabledExtensionCount;i++)extensions.push_back(ci->ppEnabledExtensionNames[i]);
        if(std::none_of(extensions.begin(),extensions.end(),[](const char *n){return !std::strcmp(n,VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME);}))
            extensions.push_back(VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME);
        local.ppEnabledExtensionNames=extensions.data();
        local.enabledExtensionCount=uint32_t(extensions.size());
    }
    VkResult r = INST(CreateInstance)(&local, alloc, out);
#else
    VkResult r = INST(CreateInstance)(ci, alloc, out);
#endif
    if (r == VK_SUCCESS)
        instance = *out;
    return r;
}
#ifdef COMMAND_DESCRIPTOR_PAGES
#ifdef COMMAND_X11_PREVIEW
// The private page path supports one application surface and one queue.
struct PreviewTarget {
    VkSurfaceKHR surface{};
    xcb_connection_t *connection{};
    xcb_window_t window{};
};
PreviewTarget previewTarget;
#endif
PROC(offscreenSurface)(VkInstance i,const void *info,const VkAllocationCallbacks *alloc,VkSurfaceKHR *out)->VkResult {
    auto p=static_cast<const VkBaseInStructure*>(info);
    if(!p||p->pNext)return VK_ERROR_FEATURE_NOT_PRESENT;
    auto create=INST(CreateHeadlessSurfaceEXT);
    if(!create)return VK_ERROR_EXTENSION_NOT_PRESENT;
    VkHeadlessSurfaceCreateInfoEXT ci{VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT};
    auto result=create(i,&ci,alloc,out);
#ifdef COMMAND_X11_PREVIEW
    if (result == VK_SUCCESS && want("COMMAND_QUERY_X11_PREVIEW")) {
        previewTarget = {};
        if (p->sType == VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR) {
            auto x = static_cast<const VkXcbSurfaceCreateInfoKHR *>(info);
            previewTarget = {*out, x->connection, x->window};
        } else if (p->sType == VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR) {
            auto x = static_cast<const VkXlibSurfaceCreateInfoKHR *>(info);
            previewTarget = {*out, XGetXCBConnection(x->dpy), xcb_window_t(x->window)};
        }
    }
#endif
    record("offscreen_surface=%d",result);
    return result;
}
#endif
PROC(DestroyInstance)(VkInstance i, const VkAllocationCallbacks *alloc)->void {
    INST(DestroyInstance)(i, alloc);
    instance = nullptr;
}

bool isTarget(VkPhysicalDevice gpu) {
    VkPhysicalDeviceProperties p;
    INST(GetPhysicalDeviceProperties)(gpu,&p);
    return want("COMMAND_QUERY_ENABLE") && p.apiVersion>=VK_API_VERSION_1_2 &&
        (p.deviceType!=VK_PHYSICAL_DEVICE_TYPE_CPU || want("COMMAND_QUERY_CPU_TEST"));
}
// Device-only, compute-query experiment. The application must opt in.
// The underlying driver still provides device addresses and all non-query features.
bool portableQueries(VkPhysicalDevice gpu) {
#ifndef COMMAND_DEVICE_BUILD
    (void)gpu;
    return false;
#else
    if(!want("COMMAND_QUERY_DEVICE_BUILD")||want("COMMAND_ONLY_FOLD")||!isTarget(gpu))return false;
    VkPhysicalDeviceProperties props{};
    INST(GetPhysicalDeviceProperties)(gpu,&props);
    if(props.deviceType!=VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU &&
       props.deviceType!=VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)return false;
    VkPhysicalDeviceBufferDeviceAddressFeatures addr{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR as{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,&addr};
    VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&as};
    INST(GetPhysicalDeviceFeatures2)(gpu,&f);
    if(!addr.bufferDeviceAddress||as.accelerationStructure)return false;
    auto next=INST(EnumerateDeviceExtensionProperties);
    uint32_t n=0;
    if(next(gpu,nullptr,&n,nullptr)!=VK_SUCCESS)return false;
    std::vector<VkExtensionProperties> list(n);
    if(next(gpu,nullptr,&n,list.data())!=VK_SUCCESS)return false;
    bool deferred=false;
    for(auto &item:list){
        if(!std::strcmp(item.extensionName,VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME))return false;
        if(!std::strcmp(item.extensionName,VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME))deferred=true;
    }
    return deferred;
#endif
}
#ifdef COMMAND_DEVICE_BUILD
PROC(GetPhysicalDeviceProperties2)(VkPhysicalDevice gpu,VkPhysicalDeviceProperties2 *out)->void {
    INST(GetPhysicalDeviceProperties2)(gpu,out);
    auto *p=chain<VkPhysicalDeviceAccelerationStructurePropertiesKHR>(out->pNext,
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR);
    if(!p||!portableQueries(gpu))return;
    auto &limits=out->properties.limits;
    *p={p->sType,p->pNext};
    p->maxGeometryCount=p->maxInstanceCount=p->maxPrimitiveCount=1u<<23;
    p->maxPerStageDescriptorAccelerationStructures=limits.maxPerStageDescriptorStorageBuffers;
    p->maxDescriptorSetAccelerationStructures=limits.maxDescriptorSetStorageBuffers;
    p->minAccelerationStructureScratchOffsetAlignment=256;
}
#endif
PROC(EnumerateDeviceExtensionProperties)(VkPhysicalDevice gpu, const char *layer, uint32_t *count,
                                         VkExtensionProperties *out)
    ->VkResult {
    auto next = INST(EnumerateDeviceExtensionProperties);
    if (layer || !isTarget(gpu))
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
    if (!has(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME)&&portableQueries(gpu)){
        list.push_back({VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,VK_KHR_ACCELERATION_STRUCTURE_SPEC_VERSION});
    }
    if (!want("COMMAND_ONLY_FOLD") &&
        has(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME)) {
        if(!has(VK_KHR_RAY_QUERY_EXTENSION_NAME))
            list.push_back({VK_KHR_RAY_QUERY_EXTENSION_NAME, VK_KHR_RAY_QUERY_SPEC_VERSION});
        if(!has(VK_KHR_RAY_TRACING_POSITION_FETCH_EXTENSION_NAME))
            list.push_back({VK_KHR_RAY_TRACING_POSITION_FETCH_EXTENSION_NAME,VK_KHR_RAY_TRACING_POSITION_FETCH_SPEC_VERSION});
        if (out)
            record("adapter=mesa-compute extensions=%zu", list.size());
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
// Add the buffer capability only for encodings actually read by our builder.
bool vertexInput(VkPhysicalDevice gpu,VkFormat format){
    return !want("COMMAND_ONLY_FOLD")&&command_bvh_vertex_format(format)&&isTarget(gpu);
}
PROC(GetPhysicalDeviceFormatProperties)(VkPhysicalDevice gpu,VkFormat format,VkFormatProperties *out)->void {
    INST(GetPhysicalDeviceFormatProperties)(gpu,format,out);
    if(vertexInput(gpu,format))out->bufferFeatures|=VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR;
}
PROC(GetPhysicalDeviceFormatProperties2)(VkPhysicalDevice gpu,VkFormat format,VkFormatProperties2 *out)->void {
    INST(GetPhysicalDeviceFormatProperties2)(gpu,format,out);
    if(!vertexInput(gpu,format))return;
    out->formatProperties.bufferFeatures|=VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR;
    if(auto *features=chain<VkFormatProperties3>(out->pNext,VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3))
        features->bufferFeatures|=VK_FORMAT_FEATURE_2_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR;
}
PROC(GetPhysicalDeviceFeatures2)(VkPhysicalDevice gpu, VkPhysicalDeviceFeatures2 *f)->void {
    INST(GetPhysicalDeviceFeatures2)(gpu, f);
    auto *as=chain<VkPhysicalDeviceAccelerationStructureFeaturesKHR>(
        f->pNext,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR);
    if(as&&portableQueries(gpu)){
        *as={as->sType,as->pNext};
        as->accelerationStructure=VK_TRUE;
    }
    auto *query = chain<VkPhysicalDeviceRayQueryFeaturesKHR>(
        f->pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR);
    auto *positions=chain<VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR>(
        f->pNext,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_POSITION_FETCH_FEATURES_KHR);
    if ((query||positions) && !want("COMMAND_ONLY_FOLD") && isTarget(gpu)) {
        VkPhysicalDeviceBufferDeviceAddressFeatures b{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
        VkPhysicalDeviceFeatures2 probe{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&b};
        INST(GetPhysicalDeviceFeatures2)(gpu,&probe);
        if(query)query->rayQuery=b.bufferDeviceAddress;
        if(positions)positions->rayTracingPositionFetch=b.bufferDeviceAddress;
    }
}
// Remove only the emulated features. Applications can enable long chains of
// unrelated extensions. Preserve every byte of each known prefix node, keep
// the original tail and never modify the caller's const chain.
struct FeatureChain {
    std::vector<std::unique_ptr<unsigned char[]>> blocks;
    static size_t sizeOf(VkStructureType type) {
        switch(type){
#include "feature_sizes.inc"
        case VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO: return sizeof(VkLayerDeviceCreateInfo);
        default: return 0;
        }
    }
    // Compatibility mode for clients that enable optional profiling but
    // only create timestamp pools. Never report or synthesize statistics.
    VkPhysicalDeviceFeatures legacy{};
    bool withoutStatistics(VkDeviceCreateInfo &ci) {
        if(ci.pEnabledFeatures){
            legacy=*ci.pEnabledFeatures;
            legacy.pipelineStatisticsQuery=VK_FALSE;
            ci.pEnabledFeatures=&legacy;
            return true;
        }
        auto p=static_cast<const VkBaseInStructure*>(ci.pNext);
        const void **dst=&ci.pNext;
        for(;p;p=p->pNext){
            size_t n=sizeOf(p->sType);
            if(!n||blocks.size()>=512)return false;
            blocks.emplace_back(new unsigned char[n]);
            auto data=blocks.back().get();
            std::memcpy(data,p,n);
            *dst=data;
            if(p->sType==VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2){
                reinterpret_cast<VkPhysicalDeviceFeatures2*>(data)->features.pipelineStatisticsQuery=VK_FALSE;
                return true;
            }
            dst=&reinterpret_cast<VkDeviceCreateInfo*>(data)->pNext;
        }
        return false;
    }
    bool replace(VkDeviceCreateInfo &ci,bool deviceBuild) {
        constexpr auto asType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
        if(deviceBuild){
            auto *as=chain<const VkPhysicalDeviceAccelerationStructureFeaturesKHR>(ci.pNext,asType);
            if(!as||!as->accelerationStructure||as->accelerationStructureCaptureReplay||
               as->accelerationStructureIndirectBuild||as->accelerationStructureHostCommands||
               as->descriptorBindingAccelerationStructureUpdateAfterBind)return false;
        }
        const void **dst=&ci.pNext;
        bool query=false;
        const VkBaseInStructure *last=nullptr;
        for(auto p=static_cast<const VkBaseInStructure*>(ci.pNext);p;p=p->pNext) {
            if(p->sType==VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR)query=true;
            else if(p->sType!=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_POSITION_FETCH_FEATURES_KHR&&
                    !(deviceBuild&&p->sType==asType))continue;
            last=p;
        }
        if(!query)return false;
        for(auto p=static_cast<const VkBaseInStructure*>(ci.pNext);p;p=p->pNext){
            if(p==last){*dst=p->pNext;return true;}
            if((deviceBuild&&p->sType==asType)||p->sType==VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR||
               p->sType==VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_POSITION_FETCH_FEATURES_KHR)continue;
            const size_t size=sizeOf(p->sType);
            if(!size||blocks.size()>=512){
                record("unsupported_feature=%u",p->sType);
                return false;
            }
            blocks.emplace_back(new unsigned char[size]);
            auto *copy=blocks.back().get();
            std::memcpy(copy,p,size);
            *dst=copy;
            dst=&reinterpret_cast<VkDeviceCreateInfo*>(copy)->pNext;
        }
        return false;
    }
};
PROC(softwareAddress)(VkDevice,const VkAccelerationStructureDeviceAddressInfoKHR*)->VkDeviceAddress;
VkDeviceAddress addressOf(VkDevice d,VkBufferDeviceAddressInfo &info) {
    auto call=DEV(GetBufferDeviceAddress);
    if(!call)call=DEV(GetBufferDeviceAddressKHR);
    return call?call(d,&info):0;
}
#ifdef COMMAND_DESCRIPTOR_PAGES
#include "page_device.h"
#endif
bool counters() {
    VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bc.size=active->temporal ? 4ull*(16+2*262144) : 16;
#ifdef COMMAND_NODE_METRICS
    if(!active->temporal)bc.size=sizeof(uint32_t)*(5+128);
#endif
    bc.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
#ifdef COMMAND_QUERY_SNAPSHOT
    if(!active->auxiliary)active->snapshot.configure();
#ifdef COMMAND_QUERY_RELAY
    if(active->relay)active->snapshot.target=UINT32_MAX;
#endif
    if(active->snapshot.target){
        bc.size=4ull*QuerySnapshot::words;
        bc.usage|=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    }
#endif
    if(DEV(CreateBuffer)(active->device,&bc,nullptr,&active->counter)!=VK_SUCCESS)return false;
    VkMemoryRequirements req;
    DEV(GetBufferMemoryRequirements)(active->device,active->counter,&req);
    VkPhysicalDeviceMemoryProperties mem;
    INST(GetPhysicalDeviceMemoryProperties)(active->card,&mem);
    VkMemoryAllocateFlagsInfo f{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
    f.flags=VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,&f};
    a.allocationSize=req.size;
    constexpr auto flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for(;a.memoryTypeIndex<mem.memoryTypeCount;a.memoryTypeIndex++)
        if((req.memoryTypeBits&(1u<<a.memoryTypeIndex)) &&
          (mem.memoryTypes[a.memoryTypeIndex].propertyFlags&flags)==flags)break;
    if(a.memoryTypeIndex>=mem.memoryTypeCount ||
       DEV(AllocateMemory)(active->device,&a,nullptr,&active->counterMemory)!=VK_SUCCESS ||
       DEV(BindBufferMemory)(active->device,active->counter,active->counterMemory,0)!=VK_SUCCESS ||
       DEV(MapMemory)(active->device,active->counterMemory,0,bc.size,0,(void**)&active->counts)!=VK_SUCCESS)return false;
    std::memset(active->counts,0,size_t(bc.size));
#ifdef COMMAND_QUERY_SNAPSHOT
    if(active->snapshot.target==1)active->counts[2]=QuerySnapshot::limit;
#endif
    VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    info.buffer=active->counter;
    auto address=addressOf(active->device,info);
    if(active->temporal)active->historyAddress=address;
    else active->statsAddress=address;
    return address!=0;
}
#ifdef COMMAND_QUERY_RELAY
PROC(DestroyDevice)(VkDevice,const VkAllocationCallbacks*)->void;
#endif
PROC(CreateDevice)(VkPhysicalDevice gpu, const VkDeviceCreateInfo *create,
                   const VkAllocationCallbacks *alloc, VkDevice *out)
    ->VkResult {
    auto *link =
        linkInfo<VkLayerDeviceCreateInfo>(create->pNext, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    if (!link || !link->u.pLayerInfo || !isTarget(gpu))
        return VK_ERROR_INITIALIZATION_FAILED;
    auto next = reinterpret_cast<PFN_vkCreateDevice>(
        link->u.pLayerInfo->pfnNextGetInstanceProcAddr(instance, "vkCreateDevice"));
    auto pending=std::make_unique<DeviceState>();
    if(want("COMMAND_QUERY_PRESENT_TIMELINE"))
        pending->timeline=std::make_unique<PresentTimeline<VkSwapchainKHR>>();
    DeviceScope scope(pending.get());
    active->next = link->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;
    VkPhysicalDeviceProperties props;
    INST(GetPhysicalDeviceProperties)(gpu, &props);
    record("device=%s pci=%04x:%04x", props.deviceName, props.vendorID, props.deviceID);
    VkDeviceCreateInfo ci = *create;
    FeatureChain features;
    std::vector<const char *> names;
    bool as=false;
    for(uint32_t i=0;i<ci.enabledExtensionCount;++i) {
        auto name=ci.ppEnabledExtensionNames[i];
        if(!want("COMMAND_ONLY_FOLD")&&!std::strcmp(name,VK_KHR_RAY_QUERY_EXTENSION_NAME)){active->enabled=true;continue;}
        if(!std::strcmp(name,VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME))as=true;
        names.push_back(name);
    }
    if(active->enabled)
        names.erase(std::remove_if(names.begin(),names.end(),[](const char *n){
            return !std::strcmp(n,VK_KHR_RAY_TRACING_POSITION_FETCH_EXTENSION_NAME);
        }),names.end());
    active->auxiliary=want("COMMAND_AUXILIARY");
    if(active->auxiliary&&(active->enabled||!as||!want("COMMAND_ONLY_FOLD")))return VK_ERROR_FEATURE_NOT_PRESENT;
    active->deviceBuild=active->enabled&&portableQueries(gpu);
    if(active->deviceBuild) {
        names.erase(std::remove_if(names.begin(),names.end(),[](const char *n){
            return !std::strcmp(n,VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
        }),names.end());
        record("device_build=compute");
    }
    if(active->enabled&&(!as||!features.replace(ci,active->deviceBuild)))return VK_ERROR_FEATURE_NOT_PRESENT;
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(active->deviceBuild&&want("COMMAND_QUERY_PAGES")){
        auto p=chain<const VkPhysicalDeviceVulkan12Features>(ci.pNext,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
        if(p){
            auto owned=std::find_if(features.blocks.begin(),features.blocks.end(),[p](auto &b){
                return static_cast<const void*>(b.get())==p;
            });
            if(owned==features.blocks.end()){record("page_error=feature_order");return VK_ERROR_FEATURE_NOT_PRESENT;}
            auto &v=*reinterpret_cast<VkPhysicalDeviceVulkan12Features*>(owned->get());
            v.descriptorIndexing=v.runtimeDescriptorArray=v.shaderSampledImageArrayNonUniformIndexing=
                v.shaderStorageBufferArrayNonUniformIndexing=v.samplerFilterMinmax=VK_FALSE;
            if(!v.bufferDeviceAddress)return VK_ERROR_FEATURE_NOT_PRESENT;
        }
        active->pages=std::make_shared<PageDevice>();
        uint32_t count=0;
        INST(GetPhysicalDeviceQueueFamilyProperties)(gpu,&count,nullptr);
        std::vector<VkQueueFamilyProperties> props(count);
        INST(GetPhysicalDeviceQueueFamilyProperties)(gpu,&count,props.data());
        for(uint32_t i=0;i<ci.queueCreateInfoCount;i++){
            auto f=ci.pQueueCreateInfos[i].queueFamilyIndex;
            if(f<count&&(props[f].queueFlags&VK_QUEUE_GRAPHICS_BIT)&&!ci.pQueueCreateInfos[i].flags){active->pages->family=f;break;}
        }
        if(active->pages->family==~0u)return VK_ERROR_FEATURE_NOT_PRESENT;
        record("page_translation=1 family=%u",active->pages->family);
    }
#endif
    active->enabled|=active->auxiliary;
    active->observeQueries=!active->enabled&&want("COMMAND_QUERY_OBSERVE");
    if(as && !active->enabled && isTarget(gpu)) {
        VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceProperties2 info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&driver};
        if(auto properties=INST(GetPhysicalDeviceProperties2)) {
            properties(gpu,&info);
            active->orderScratch=driver.driverID==VK_DRIVER_ID_MESA_KOSMICKRISP;
        }
        if(active->orderScratch)record("native_build_scratch_order=1");
    }
    if(want("COMMAND_QUERY_OPTIONAL_STATISTICS")){
        const auto *core=chain<const VkPhysicalDeviceFeatures2>(ci.pNext,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
        auto requested=ci.pEnabledFeatures?ci.pEnabledFeatures:(core?&core->features:nullptr);
        VkPhysicalDeviceFeatures available{};
        INST(GetPhysicalDeviceFeatures)(gpu,&available);
        if(requested&&requested->pipelineStatisticsQuery&&!available.pipelineStatisticsQuery){
            if(!features.withoutStatistics(ci))return VK_ERROR_FEATURE_NOT_PRESENT;
            active->skipStatistics=true;
            record("optional_statistics=disabled");
        }
    }
#ifdef COMMAND_ZERO_MEMORY_EXT
    VkPhysicalDeviceZeroInitializeDeviceMemoryFeaturesEXT init{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ZERO_INITIALIZE_DEVICE_MEMORY_FEATURES_EXT};
    // Opt in only on request. Do not report this feature on behalf of the driver.
    if(want("COMMAND_QUERY_ZERO_MEMORY")) {
        const auto ext=VK_EXT_ZERO_INITIALIZE_DEVICE_MEMORY_EXTENSION_NAME;
        VkPhysicalDeviceFeatures2 available{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&init};
        if(auto get=INST(GetPhysicalDeviceFeatures2)) get(gpu,&available);
        if(!init.zeroInitializeDeviceMemory)return VK_ERROR_FEATURE_NOT_PRESENT;
        if(auto original=chain<const VkPhysicalDeviceZeroInitializeDeviceMemoryFeaturesEXT>(ci.pNext,init.sType)){
            if(!original->zeroInitializeDeviceMemory)return VK_ERROR_FEATURE_NOT_PRESENT;
        } else {
            init.pNext=const_cast<void*>(ci.pNext);
            ci.pNext=&init;
        }
        if(std::none_of(names.begin(),names.end(),[&](const char *n){return !std::strcmp(ext,n);}))
            names.push_back(ext);
        active->clearMemory=true;
    }
#endif
#ifdef COMMAND_QUERY_RELAY
    auto endpoint=std::getenv("COMMAND_QUERY_SOCKET");
    if(!endpoint||!*endpoint||!active->enabled||active->auxiliary||
       props.deviceType!=VK_PHYSICAL_DEVICE_TYPE_CPU||ci.queueCreateInfoCount!=1||
       ci.pQueueCreateInfos[0].queueCount!=1)return VK_ERROR_FEATURE_NOT_PRESENT;
    active->relay=std::make_shared<QueryRelay>();
#endif
#ifdef COMMAND_DESCRIPTOR_PAGES
    VkPhysicalDeviceSubgroupSizeControlFeatures groups{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES};
    if(active->pages && want("COMMAND_QUERY_FULL_GROUPS")) {
        VkPhysicalDeviceSubgroupSizeControlProperties limits{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES};
        VkPhysicalDeviceProperties2 deviceProps{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&limits};
        VkPhysicalDeviceFeatures2 available{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&groups};
        INST(GetPhysicalDeviceFeatures2)(gpu,&available);
        INST(GetPhysicalDeviceProperties2)(gpu,&deviceProps);
        if(!groups.computeFullSubgroups || !groups.subgroupSizeControl ||
           !(limits.requiredSubgroupSizeStages&VK_SHADER_STAGE_COMPUTE_BIT) || !limits.minSubgroupSize)
            return VK_ERROR_FEATURE_NOT_PRESENT;
        if(auto core=chain<const VkPhysicalDeviceVulkan13Features>(ci.pNext,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES)){
            if(!core->computeFullSubgroups||!core->subgroupSizeControl)return VK_ERROR_FEATURE_NOT_PRESENT;
        }else if(auto enabled=chain<const VkPhysicalDeviceSubgroupSizeControlFeatures>(ci.pNext,groups.sType)){
            if(!enabled->computeFullSubgroups||!enabled->subgroupSizeControl)return VK_ERROR_FEATURE_NOT_PRESENT;
        }else{
            groups.pNext=const_cast<void*>(ci.pNext);
            ci.pNext=&groups;
            const auto ext=VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME;
            if(std::none_of(names.begin(),names.end(),[&](const char *n){return !std::strcmp(n,ext);}))
                names.push_back(ext);
        }
        active->pages->groupWidth=limits.minSubgroupSize;
        active->pages->maxGroups=limits.maxComputeWorkgroupSubgroups;
        record("subgroup_width=%u",limits.minSubgroupSize);
    }
#endif
#ifdef COMMAND_X11_SHM
    if(active->pages && want("COMMAND_QUERY_X11_PREVIEW") && want("COMMAND_QUERY_PREVIEW_SHM") &&
       want("COMMAND_QUERY_PREVIEW_IMPORT") && props.apiVersion >= VK_API_VERSION_1_1) {
        const char *ext = VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME;
        auto enumerate = INST(EnumerateDeviceExtensionProperties);
        uint32_t n = 0;
        if (enumerate(gpu, nullptr, &n, nullptr) == VK_SUCCESS) {
            std::vector<VkExtensionProperties> available(n);
            if (enumerate(gpu, nullptr, &n, available.data()) == VK_SUCCESS &&
                std::any_of(available.begin(), available.end(), [ext](const auto &p){return !std::strcmp(ext,p.extensionName);})) {
                if (std::none_of(names.begin(),names.end(),[ext](auto s){return !std::strcmp(s,ext);}))
                    names.push_back(ext);
                active->pages->previewImport = true;
            }
        }
    }
#endif
    ci.ppEnabledExtensionNames=names.data();
    ci.enabledExtensionCount=uint32_t(names.size());
    auto r=next(gpu,&ci,alloc,out);
    record("create_device=%d adapter=%s proof=%d",r,active->auxiliary?"auxiliary":active->enabled?"compute":"pass",int(want("COMMAND_QUERY_PROOF")));
    if(r!=VK_SUCCESS)return r;
    active->device=*out;active->card=gpu;
    {
        std::lock_guard<std::mutex> lock(deviceLock);
        devices.emplace(dispatchKey(*out),std::move(pending));
    }
#ifdef _WIN32
    if(!capture.start()){record("capture_error=start");++failures;}
#endif
    if(active->enabled||active->observeQueries)gpu_time::start(ci,props);
    if(active->enabled) {
#define SET(f) active->api.f=DEV(f);
        COMMAND_BVH_PROCS(SET)
#undef SET
        active->api.GetAccelerationStructureDeviceAddressKHR=&softwareAddress;
#ifdef COMMAND_QUERY_RELAY
        if(!counters()) {
            ++failures;record("relay_counter_error=1");
            DestroyDevice(*out,alloc);*out=VK_NULL_HANDLE;
            return VK_ERROR_OUT_OF_DEVICE_MEMORY;
        }
        try {active->relay->start(active,endpoint);}
        catch(const std::exception &e){
            record("relay_start=%s",e.what());
            DestroyDevice(*out,alloc);*out=VK_NULL_HANDLE;
            return VK_ERROR_INITIALIZATION_FAILED;
        }
#else
#ifdef COMMAND_TEMPORAL
        active->temporal=want("COMMAND_QUERY_TEMPORAL") && !want("COMMAND_QUERY_PROOF") && !active->auxiliary;
        if(active->temporal)record("temporal_history slots=262144 banks=2 sample=128 direction_bits=9 families=%u first_queues=%u",
            ci.queueCreateInfoCount,ci.pQueueCreateInfos[0].queueCount);
#endif
        if((active->temporal||want("COMMAND_QUERY_PROOF"))&&!counters()) {
            record("counter_error=1");++failures;
        }
#endif
    }
    return r;
}

struct Structure {VkBuffer buffer;VkDeviceSize offset,size;VkDeviceAddress address;};
// In auxiliary mode the application retains its native handles. The second
// half of each allocation contains a separate Command tree.
std::map<VkAccelerationStructureKHR,Structure> mirrors;
std::map<VkDeviceAddress,VkDeviceAddress> references;
static Structure *get(VkAccelerationStructureKHR h){
    if(!h||!active->auxiliary)return reinterpret_cast<Structure*>(h);
    std::lock_guard<std::mutex> guard(objects);
    auto it=mirrors.find(h);
    return it==mirrors.end()?nullptr:&it->second;
}
PROC(softwareAddress)(VkDevice,const VkAccelerationStructureDeviceAddressInfoKHR *info)->VkDeviceAddress {
    auto s=get(info->accelerationStructure);
    return s?s->address:0;
}
// Private handles must never be passed to a native ICD, even as debug labels.
PROC(DebugMarkerSetObjectNameEXT)(VkDevice d,const VkDebugMarkerObjectNameInfoEXT *name)->VkResult {
    DeviceScope scope(lookup(d));
    if(active->enabled&&name->objectType==VK_DEBUG_REPORT_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR_EXT)return VK_SUCCESS;
    auto next=DEV(DebugMarkerSetObjectNameEXT);
    return next?next(d,name):VK_ERROR_EXTENSION_NOT_PRESENT;
}
PROC(SetDebugUtilsObjectNameEXT)(VkDevice d,const VkDebugUtilsObjectNameInfoEXT *name)->VkResult {
    DeviceScope scope(lookup(d));
    if(active->enabled&&name->objectType==VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR)return VK_SUCCESS;
    auto next=DEV(SetDebugUtilsObjectNameEXT);
    return next?next(d,name):VK_ERROR_EXTENSION_NOT_PRESENT;
}
PROC(CreateQueryPool)(VkDevice d,const VkQueryPoolCreateInfo *info,const VkAllocationCallbacks *a,VkQueryPool *out)->VkResult {
    DeviceScope scope(lookup(d));
    if(active->skipStatistics&&info->queryType==VK_QUERY_TYPE_PIPELINE_STATISTICS){
        ++failures;record("unsupported_statistics_pool=1");return VK_ERROR_FEATURE_NOT_PRESENT;
    }
    return DEV(CreateQueryPool)(d,info,a,out);
}
PROC(CreateBuffer)(VkDevice d,const VkBufferCreateInfo *info,const VkAllocationCallbacks *a,VkBuffer *out)->VkResult {
    DeviceScope scope(lookup(d));
    auto b=*info;
#ifdef COMMAND_DESCRIPTOR_PAGES
    pendingImage=false;
    if(active->pages&&active->pages->compact&&active->pages->sawBatch&&b.usage==VK_BUFFER_USAGE_TRANSFER_SRC_BIT){
        b.size=std::min(b.size,PageDevice::scratchBytes);
        auto r=DEV(CreateBuffer)(d,&b,a,out);
        if(!r){
            std::lock_guard<std::mutex> g(active->pages->lock);
            active->pages->streams[*out]=PageDevice::Stream{info->size};
            record("stream_source bytes=%llu",(unsigned long long)info->size);
        }
        return r;
    }
    if(active->pages&&(b.usage&VK_BUFFER_USAGE_STORAGE_BUFFER_BIT))b.usage|=VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
#endif
    if(active->enabled&&(b.usage&VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR))
        b.usage|=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
#ifdef COMMAND_QUERY_SNAPSHOT
    if(active->snapshot.target&&(b.usage&VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR))
        b.usage|=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
#endif
    if(active->auxiliary&&(b.usage&VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR))
        b.usage|=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if(active->deviceBuild){
        constexpr auto input=VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
        if(b.usage&input)b.usage|=VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        b.usage&=~(input|VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR);
    }
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(active->pages&&b.size>=1048576)record("large_buffer size=%llu usage=%x",(unsigned long long)b.size,b.usage);
#endif
    return DEV(CreateBuffer)(d,&b,a,out);
}
PROC(CreateAccelerationStructureKHR)(VkDevice d,const VkAccelerationStructureCreateInfoKHR *info,
                                      const VkAllocationCallbacks *a,VkAccelerationStructureKHR *out)->VkResult {
    DeviceScope scope(lookup(d));
    if(!active->enabled)return DEV(CreateAccelerationStructureKHR)(d,info,a,out);
    VkBufferDeviceAddressInfo ba{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    ba.buffer=info->buffer;
    auto addr=addressOf(d,ba);
    if(!addr||info->size<40||info->createFlags) {record("structure_error=1");return VK_ERROR_FEATURE_NOT_PRESENT;}
    if(active->auxiliary){
        auto native=*info;
        native.size=(info->size/2)&~VkDeviceSize(255);
        auto r=DEV(CreateAccelerationStructureKHR)(d,&native,a,out);
        if(r!=VK_SUCCESS)return r;
        Structure s{info->buffer,info->offset+native.size,native.size,addr+info->offset+native.size};
        std::lock_guard<std::mutex> guard(objects);
        mirrors.emplace(*out,s);
        return VK_SUCCESS;
    }
    auto *h=new(std::nothrow) Structure{info->buffer,info->offset,info->size,addr+info->offset};
    *out=reinterpret_cast<VkAccelerationStructureKHR>(h);
    return h?VK_SUCCESS:VK_ERROR_OUT_OF_HOST_MEMORY;
}
PROC(DestroyAccelerationStructureKHR)(VkDevice d,VkAccelerationStructureKHR h,const VkAllocationCallbacks *a)->void {
    DeviceScope scope(lookup(d));
    if(!active->enabled)return DEV(DestroyAccelerationStructureKHR)(d,h,a);
    if(active->auxiliary){
        if(h){
            std::lock_guard<std::mutex> guard(objects);
            auto s=mirrors.find(h);
            if(s!=mirrors.end()){
                for(auto it=references.begin();it!=references.end();)
                    if(it->second==s->second.address)it=references.erase(it);else ++it;
                mirrors.erase(s);
            }
        }
        return DEV(DestroyAccelerationStructureKHR)(d,h,a);
    }
    delete get(h);
}
PROC(GetAccelerationStructureDeviceAddressKHR)(VkDevice d,const VkAccelerationStructureDeviceAddressInfoKHR *info)->VkDeviceAddress {
    DeviceScope scope(lookup(d));
    if(!active->enabled)return DEV(GetAccelerationStructureDeviceAddressKHR)(d,info);
    auto sw=softwareAddress(d,info);
    if(!active->auxiliary)return sw;
    auto native=DEV(GetAccelerationStructureDeviceAddressKHR)(d,info);
    std::lock_guard<std::mutex> guard(objects);
    if(!sw||!native){++failures;record("reference_error=0");return 0;}
    references[native]=sw;
    return native;
}
PROC(GetAccelerationStructureBuildSizesKHR)(VkDevice d,VkAccelerationStructureBuildTypeKHR type,
    const VkAccelerationStructureBuildGeometryInfoKHR *info,const uint32_t *counts,VkAccelerationStructureBuildSizesInfoKHR *size)->void {
    DeviceScope scope(lookup(d));
    if(!active->enabled)return DEV(GetAccelerationStructureBuildSizesKHR)(d,type,info,counts,size);
    command_bvh_sizes(info,counts,size);
    if(active->auxiliary){
        VkDeviceSize bytes=size->accelerationStructureSize;
        if(info->type==VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR)bytes+=addressTable;
        DEV(GetAccelerationStructureBuildSizesKHR)(d,type,info,counts,size);
        size->accelerationStructureSize=2*((std::max(bytes,size->accelerationStructureSize)+255)&~VkDeviceSize(255));
        return;
    }
    // Keep a nonzero scratch reservation for callers that allocate a buffer unconditionally.
    size->buildScratchSize=size->updateScratchSize=256;
}
// Consecutive Metal builds may still be using the same temporary storage.
// A dependency to a later shader consumer alone does not order the next
// build. Order repeated scratch bases across calls, never split a batch.
static void orderBuildScratch(VkCommandBuffer cb,uint32_t n,
                              const VkAccelerationStructureBuildGeometryInfoKHR *infos) {
    {
        std::lock_guard<std::mutex> guard(state);
        auto &pending=active->contexts[cb].buildScratch;
        bool reused=false;
        for(uint32_t i=0;i<n;++i)
            if(pending.count(infos[i].scratchData.deviceAddress)){reused=true;break;}
        if(reused)pending.clear();
        for(uint32_t i=0;i<n;++i)
            if(auto address=infos[i].scratchData.deviceAddress)pending.insert(address);
        if(!reused)return;
    }
    constexpr auto stage=VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
    constexpr VkAccessFlags access=VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR |
                                   VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,access,access};
    DEV(CmdPipelineBarrier)(cb,stage,stage,0,1,&barrier,0,nullptr,0,nullptr);
}
PROC(CmdBuildAccelerationStructuresKHR)(VkCommandBuffer cb,uint32_t n,const VkAccelerationStructureBuildGeometryInfoKHR *infos,
                                         const VkAccelerationStructureBuildRangeInfoKHR *const *ranges)->void {
    DeviceScope scope(lookup(cb));
    uint32_t group=gpu_time::bottom;
    if(n&&infos[0].type==VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR)group=gpu_time::top;
    if(gpu_time::pool)for(uint32_t i=1;i<n;i++)
        if(infos[i].type!=infos[0].type)group=gpu_time::mixed;
    if(!active->enabled){
        if(active->observeQueries){
            builds+=n;
            for(uint32_t i=0;i<n;i++)if(infos[i].type==VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR)++topBuilds;
        }
        gpu_time::Scope sample(cb,group);
        if(active->orderScratch)orderBuildScratch(cb,n,infos);
        return DEV(CmdBuildAccelerationStructuresKHR)(cb,n,infos,ranges);
    }
    for(uint32_t i=0;i<n;i++) {
        std::vector<uint32_t> counts;
        for(uint32_t g=0;g<infos[i].geometryCount;g++)counts.push_back(ranges[i][g].primitiveCount);
        VkAccelerationStructureBuildSizesInfoKHR size{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        command_bvh_sizes(&infos[i],counts.data(),&size);
        auto dest=get(infos[i].dstAccelerationStructure);
        bool mirror=active->auxiliary&&infos[i].type==VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
        if(!dest||!size.accelerationStructureSize||size.accelerationStructureSize+(mirror?addressTable:0)>dest->size){
            ++failures;record("size_error=1");return;
        }
        if(mirror){
            std::vector<uint32_t> table;
            {
                std::lock_guard<std::mutex> guard(objects);
                if(references.size()>4095){++failures;record("table_error=capacity");return;}
                table.push_back(uint32_t(references.size()));
                for(auto [key,value]:references){
                    table.insert(table.end(),{uint32_t(key),uint32_t(key>>32),uint32_t(value),uint32_t(value>>32)});
                }
            }
            if(!topBuilds)record("mirror_references=%u",table.front());
            VkMemoryBarrier sync{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            sync.srcAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
            sync.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
            DEV(CmdPipelineBarrier)(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&sync,0,nullptr,0,nullptr);
            DEV(CmdUpdateBuffer)(cb,dest->buffer,dest->offset+size.accelerationStructureSize,table.size()*4,table.data());
        }
        if(infos[i].type==VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR)++topBuilds;
    }
    if(active->auxiliary)DEV(CmdBuildAccelerationStructuresKHR)(cb,n,infos,ranges);
    gpu_time::Scope sample(cb,group);
    auto result=command_bvh_record(active->device,&active->api,cb,n,infos,ranges,true);
    if(result!=VK_SUCCESS){record("build_error=%d",result);++failures;return;}
#ifdef COMMAND_QUERY_SNAPSHOT
    if(active->snapshot.target&&active->counts) {
        VkMemoryBarrier sync{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        sync.srcAccessMask=sync.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
        auto fence=[&]{DEV(CmdPipelineBarrier)(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&sync,0,nullptr,0,nullptr);};
        fence();
        for(uint32_t i=0;i<n;i++){
            auto d=get(infos[i].dstAccelerationStructure);
            auto offset=active->snapshot.reserve(d->address,d->size);
            if(!offset)continue;
            VkBufferCopy copy{d->offset,offset,d->size};
            DEV(CmdCopyBuffer)(cb,d->buffer,active->counter,1,&copy);
        }
        fence();
    }
#endif
    if((builds+=n)==n)record("first_compute_build=%u",n);
    std::lock_guard<std::mutex> guard(state);
    auto &ctx=active->contexts[cb];
    if(ctx.compute)active->api.CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,ctx.compute);
    for(auto &p:ctx.pushes)active->api.CmdPushConstants(cb,p.layout,p.stages,p.offset,uint32_t(p.data.size()),p.data.data());
}

constexpr VkDescriptorType AS=VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
constexpr VkDescriptorType SSBO=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
PROC(CreateDescriptorSetLayout)(VkDevice d,const VkDescriptorSetLayoutCreateInfo *ci,const VkAllocationCallbacks *alloc,
                                 VkDescriptorSetLayout *out)->VkResult {
    DeviceScope scope(lookup(d));
    if(!active->enabled||!ci->bindingCount)return DEV(CreateDescriptorSetLayout)(d,ci,alloc,out);
    std::vector<VkDescriptorSetLayoutBinding> b(ci->pBindings,ci->pBindings+ci->bindingCount);
    Bindings selected;
    for(auto &v:b)if(v.descriptorType==AS){
        if(active->auxiliary&&v.stageFlags!=VK_SHADER_STAGE_COMPUTE_BIT){
            if(v.stageFlags&VK_SHADER_STAGE_COMPUTE_BIT){
                record("layout_error=mixed_stages");++failures;return VK_ERROR_FEATURE_NOT_PRESENT;
            }
            continue;
        }
        selected.insert(v.binding);
        v.descriptorType=SSBO;
    }
#ifdef COMMAND_DESCRIPTOR_PAGES
    PageDevice::Layout layout;
    if(active->pages&&!active->pages->remap(b,layout)){
        record("page_layout_error=unsupported");return VK_ERROR_FEATURE_NOT_PRESENT;
    }
    if(active->pages&&b.size()!=ci->bindingCount&&ci->pNext){
        record("page_layout_error=binding_chain");return VK_ERROR_FEATURE_NOT_PRESENT;
    }
    auto info=*ci;info.pBindings=b.data();info.bindingCount=uint32_t(b.size());
#else
    auto info=*ci;info.pBindings=b.data();
#endif
    auto result=DEV(CreateDescriptorSetLayout)(d,&info,alloc,out);
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(active->pages&&result==VK_SUCCESS){
        std::lock_guard<std::mutex> guard(active->pages->lock);
        active->pages->layouts[*out]=std::move(layout);
    }
#endif
    if(active->auxiliary&&result==VK_SUCCESS){
        std::lock_guard<std::mutex> guard(objects);
        active->computeLayouts[*out]=std::move(selected);
    }
    return result;
}
PROC(AllocateDescriptorSets)(VkDevice d,const VkDescriptorSetAllocateInfo *ci,VkDescriptorSet *sets)->VkResult {
    DeviceScope scope(lookup(d));
    auto r=DEV(AllocateDescriptorSets)(d,ci,sets);
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(active->pages&&!r)for(uint32_t i=0;i<ci->descriptorSetCount;i++)
        if(!active->pages->setup(sets[i],ci->pSetLayouts[i]))return VK_ERROR_OUT_OF_DEVICE_MEMORY;
#endif
    if(active->auxiliary&&r==VK_SUCCESS){
        std::lock_guard<std::mutex> guard(objects);
        for(uint32_t i=0;i<ci->descriptorSetCount;i++)
            active->computeSets[sets[i]]=active->computeLayouts[ci->pSetLayouts[i]];
    }
    return r;
}
PROC(CreateDescriptorPool)(VkDevice d,const VkDescriptorPoolCreateInfo *ci,const VkAllocationCallbacks *alloc,
                           VkDescriptorPool *out)->VkResult {
    DeviceScope scope(lookup(d));
    if(!active->enabled||!ci->poolSizeCount)return DEV(CreateDescriptorPool)(d,ci,alloc,out);
    std::vector<VkDescriptorPoolSize> b(ci->pPoolSizes,ci->pPoolSizes+ci->poolSizeCount);
    for(uint32_t i=0;i<ci->poolSizeCount;++i)if(b[i].type==AS){
        if(active->auxiliary)b.push_back({SSBO,b[i].descriptorCount});
        else b[i].type=SSBO;
    }
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(active->pages)b.push_back({SSBO,ci->maxSets*3});
#endif
    auto info=*ci;info.pPoolSizes=b.data();info.poolSizeCount=uint32_t(b.size());
    return DEV(CreateDescriptorPool)(d,&info,alloc,out);
}
struct Writes {
    std::vector<VkWriteDescriptorSet> w;
    std::vector<VkDescriptorBufferInfo> buffers;
    const VkWriteDescriptorSet *convert(uint32_t n,const VkWriteDescriptorSet *src) {
        if(!active->enabled)return src;
        unsigned total=0;
        for(unsigned i=0;i<n;i++)if(src[i].descriptorType==AS)total+=src[i].descriptorCount;
        if(!total)return src;
        buffers.reserve(total);w.assign(src,src+n);
        for(auto &x:w)if(x.descriptorType==AS) {
            if(active->auxiliary){
                std::lock_guard<std::mutex> guard(objects);
                if(!active->computeSets[x.dstSet].count(x.dstBinding))continue;
            }
            auto *a=chain<VkWriteDescriptorSetAccelerationStructureKHR>(x.pNext,
                       VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR);
            if(!a||a->accelerationStructureCount!=x.descriptorCount){++failures;record("descriptor_error=1");return nullptr;}
            auto start=buffers.size();
            for(unsigned i=0;i<x.descriptorCount;i++) {
                auto *h=get(a->pAccelerationStructures[i]);
                buffers.push_back(h?VkDescriptorBufferInfo{h->buffer,h->offset,40}:VkDescriptorBufferInfo{VK_NULL_HANDLE,0,VK_WHOLE_SIZE});
            }
            x.pNext=nullptr;x.descriptorType=SSBO;x.pBufferInfo=buffers.data()+start;
        }
        return w.data();
    }
};
PROC(UpdateDescriptorSets)(VkDevice d,uint32_t n,const VkWriteDescriptorSet *src,uint32_t copies,const VkCopyDescriptorSet *copy)->void {
    DeviceScope scope(lookup(d));
    Writes w;
    auto data=w.convert(n,src);
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(active->pages&&(data||!n))return active->pages->update(n,data,copies,copy);
#endif
    if(data||!n)DEV(UpdateDescriptorSets)(d,n,data,copies,copy);
}
PROC(CmdPushDescriptorSetKHR)(VkCommandBuffer cb,VkPipelineBindPoint bind,VkPipelineLayout layout,
                             uint32_t set,uint32_t n,const VkWriteDescriptorSet *src)->void {
    DeviceScope scope(lookup(cb));
    Writes w;
    auto data=w.convert(n,src);
    if(data||!n)DEV(CmdPushDescriptorSetKHR)(cb,bind,layout,set,n,data);
}
static VkResult makeShader(VkDevice d,const VkShaderModuleCreateInfo *ci,const VkAllocationCallbacks *a,
                           VkShaderModule *out,bool schedule) {
    DeviceScope scope(lookup(d));
    try{
#ifdef COMMAND_DESCRIPTOR_PAGES
        std::vector<uint32_t> paged;
#endif
        std::vector<uint32_t> folded;
        auto adjusted=*ci;
        // Page translation inserts subgroup ballots to resolve descriptors.
        // Inspect the application's original launch semantics before that pass.
        std::vector<uint32_t> coherent,original;
        bool nested=want("COMMAND_QUERY_NESTED_TILES");
        const bool groups=nested||want("COMMAND_QUERY_GROUP_TILES");
#ifdef COMMAND_DESCRIPTOR_PAGES
        // Changing membership of the ballot groups produced reproducible
        // image differences. Keep the outer permutation, but never exchange
        // lanes in nested mode while descriptor pages are active.
        if(active->pages)nested=false;
#endif
        const bool vertical=!groups && want("COMMAND_QUERY_VERTICAL");
        if(schedule && active->enabled && (groups||vertical||want("COMMAND_QUERY_COHERENT")) &&
           (!groups||(!ci->pNext&&!ci->flags))){
            coherent=coherentQueries(ci->pCode,ci->codeSize/4,nested?QueryTile::Nested:
                groups?QueryTile::Groups:vertical?QueryTile::Vertical:QueryTile::Lanes);
            if(!coherent.empty()){
                if(groups)original.assign(ci->pCode,ci->pCode+ci->codeSize/4);
                if(groups && !nested && want("COMMAND_QUERY_NESTED_TILES"))
                    record("group_fallback=descriptor_pages");
                record("coherent_rays tile=%s unit=%s bytes=%zu output=%zu",
                       vertical?"2x4":"4x2",nested?"nested":groups?"group":"lane",ci->codeSize,coherent.size()*4);
                adjusted.pCode=coherent.data();adjusted.codeSize=coherent.size()*4;ci=&adjusted;
            }
        }
        if(want("COMMAND_FOLD_GROUPS")) {
            folded=stabilizeGroups(ci->pCode,ci->codeSize/4);
            if(!folded.empty()){
                record("fold_group bytes=%zu output=%zu",ci->codeSize,folded.size()*4);
                adjusted.pCode=folded.data();adjusted.codeSize=folded.size()*4;
                ci=&adjusted;
#ifdef COMMAND_DESCRIPTOR_PAGES
            }
        }
        if(active->pages){
            paged=pageDescriptors(ci->pCode,ci->codeSize/4);
            if(!paged.empty()){
                adjusted.pCode=paged.data();adjusted.codeSize=paged.size()*4;ci=&adjusted;
#endif
            }
        }
        if(!active->enabled){
            auto r=DEV(CreateShaderModule)(d,ci,a,out);
            if(active->observeQueries&&r==VK_SUCCESS){
                // OpRayQueryInitializeKHR in an unchanged hardware module.
                for(size_t i=5;i<ci->codeSize/4&&ci->pCode[i]>>16;i+=ci->pCode[i]>>16)
                    if((ci->pCode[i]&65535)==4473) {
                        record("native_query bytes=%zu",ci->codeSize);
                        std::lock_guard<std::mutex> guard(state);
                        ++modules;active->shaders.insert(*out);break;
                    }
            }
            return r;
        }
        if(active->auxiliary){
            bool inlineQuery=false;
            for(size_t i=5;i<ci->codeSize/4&&ci->pCode[i]>>16;i+=ci->pCode[i]>>16)
                if((ci->pCode[i]&65535)==17&&i+1<ci->codeSize/4&&ci->pCode[i+1]==4472)inlineQuery=true;
            if(!inlineQuery)return DEV(CreateShaderModule)(d,ci,a,out);
        }
        bool traversal=false;
        auto lowered=lowerQuery(ci->pCode,ci->codeSize/4,active->statsAddress,&traversal,active->auxiliary,active->historyAddress);
        if(lowered.empty()){
            auto result=DEV(CreateShaderModule)(d,ci,a,out);
            if(result==VK_SUCCESS && gpu_time::pool && gpu_time::detail){
                std::lock_guard<std::mutex> guard(state);
                active->moduleSizes[*out]=ci->codeSize;
            }
#ifdef COMMAND_DESCRIPTOR_PAGES
            if(result==VK_SUCCESS && active->pages && active->pages->fullGroup(*ci)){
                std::lock_guard<std::mutex> guard(state);
                active->pages->arithmeticModules.insert(*out);
            }
#endif
            return result;
        }
#ifdef COMMAND_QUERY_RELAY
        std::vector<uint32_t> gather;
        if(traversal){
            gather=gatherQuery(ci->pCode,ci->codeSize/4,active->statsAddress);
            if(gather.empty()){
                record("relay_unsupported_module=1");
                return VK_ERROR_FEATURE_NOT_PRESENT;
            }
        }
#endif
        auto p=*ci;p.pCode=lowered.data();p.codeSize=lowered.size()*4;
        auto r=DEV(CreateShaderModule)(d,&p,a,out);
        if(!traversal){
            record("unused_query_types bytes=%zu result=%d",ci->codeSize,r);
            if(r!=VK_SUCCESS)++failures;
            return r;
        }
        record("lower_query bytes=%zu result=%d",ci->codeSize,r);
        if(r==VK_SUCCESS) {
            std::lock_guard<std::mutex> guard(state);
#ifdef COMMAND_QUERY_RELAY
            p.pCode=gather.data();p.codeSize=gather.size()*4;
            VkShaderModule copy{};
            auto rc=DEV(CreateShaderModule)(d,&p,nullptr,&copy);
            if(rc!=VK_SUCCESS){DEV(DestroyShaderModule)(d,*out,a);*out=VK_NULL_HANDLE;return rc;}
            active->relay->gathers.emplace(*out,copy);
#endif
            ++modules;active->shaders.insert(*out);
            if(!original.empty())active->groupSources.emplace(*out,std::move(original));
        }else ++failures;
        return r;
    }catch(const std::exception &e) {
        ++failures;record("lower_error=%s",e.what());return VK_ERROR_FEATURE_NOT_PRESENT;
    }
}
PROC(CreateShaderModule)(VkDevice d,const VkShaderModuleCreateInfo *ci,const VkAllocationCallbacks *a,
                        VkShaderModule *out)->VkResult {
    return makeShader(d,ci,a,out,true);
}
PROC(DestroyShaderModule)(VkDevice d,VkShaderModule m,const VkAllocationCallbacks *a)->void {
    DeviceScope scope(lookup(d));
    {std::lock_guard<std::mutex> guard(state);active->shaders.erase(m);active->moduleSizes.erase(m);
        active->groupSources.erase(m);
#ifdef COMMAND_DESCRIPTOR_PAGES
        if(active->pages)active->pages->arithmeticModules.erase(m);
#endif
    }
#ifdef COMMAND_QUERY_RELAY
    {
        std::lock_guard<std::mutex> guard(state);
        auto &map=active->relay->gathers;
        auto it=map.find(m);
        if(it!=map.end()){DEV(DestroyShaderModule)(d,it->second,nullptr);map.erase(it);}
    }
#endif
    DEV(DestroyShaderModule)(d,m,a);
}
static bool allowsDispatchBase(const VkComputePipelineCreateInfo &info) {
#ifdef VK_KHR_maintenance5
    if(auto flags=chain<VkPipelineCreateFlags2CreateInfoKHR>(info.pNext,VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR))
        return flags->flags&VK_PIPELINE_CREATE_DISPATCH_BASE_BIT;
#endif
    return info.flags&VK_PIPELINE_CREATE_DISPATCH_BASE_BIT;
}
PROC(CreateComputePipelines)(VkDevice d,VkPipelineCache cache,uint32_t n,const VkComputePipelineCreateInfo *info,
                             const VkAllocationCallbacks *a,VkPipeline *out)->VkResult {
    DeviceScope scope(lookup(d));
    // NumWorkgroups does not expose the dispatch origin. Moving groups
    // across a nonzero base can address invocations outside the dispatch.
    // A single shader may be shared by base and zero-origin pipelines.
    struct TemporaryShaders {
        VkDevice device;
        std::vector<VkShaderModule> modules;
        ~TemporaryShaders(){for(auto m:modules)DestroyShaderModule(device,m,nullptr);}
    } temporary{d,{}};
    std::vector<VkComputePipelineCreateInfo> adjusted;
    for(uint32_t i=0;i<n;++i){
        if(!allowsDispatchBase(info[i]))continue;
        VkShaderModuleCreateInfo source{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        {
            std::lock_guard<std::mutex> guard(state);
            auto it=active->groupSources.find(info[i].stage.module);
            if(it==active->groupSources.end())continue;
            // The caller keeps the source module alive throughout creation.
            source.codeSize=it->second.size()*4;
            source.pCode=it->second.data();
        }
        if(adjusted.empty())adjusted.assign(info,info+n);
        VkShaderModule fallback{};
        auto result=makeShader(d,&source,nullptr,&fallback,false);
        if(result!=VK_SUCCESS){
            std::fill_n(out,n,VkPipeline{});
            return result;
        }
        temporary.modules.push_back(fallback);
        adjusted[i].stage.module=fallback;
        record("group_fallback=dispatch_base index=%u",i);
    }
#ifdef COMMAND_DESCRIPTOR_PAGES
    VkPipelineShaderStageRequiredSubgroupSizeCreateInfo required{
        VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO};
    if(auto p=active->pages; p && p->groupWidth && n) {
        std::lock_guard<std::mutex> guard(state);
        required.requiredSubgroupSize=p->groupWidth;
        for(uint32_t i=0;i<n;++i) {
            const auto &s=info[i].stage;
            if(s.pNext || s.flags || !p->arithmeticModules.count(s.module))continue;
            if(adjusted.empty())adjusted.assign(info,info+n);
            adjusted[i].stage.pNext=&required;
            adjusted[i].stage.flags=VK_PIPELINE_SHADER_STAGE_CREATE_REQUIRE_FULL_SUBGROUPS_BIT;
            record("full_subgroup_pipeline=%u",required.requiredSubgroupSize);
        }
    }
#endif
    if(!adjusted.empty())info=adjusted.data();
    auto r=DEV(CreateComputePipelines)(d,cache,n,info,a,out);
    std::lock_guard<std::mutex> guard(state);
    for(uint32_t i=0;i<n;i++)if(active->shaders.count(info[i].stage.module)){
#ifdef COMMAND_QUERY_RELAY
        if(r==VK_SUCCESS){
            auto ci=info[i];
            ci.stage.module=active->relay->gathers.at(ci.stage.module);
            ci.flags&=~VK_PIPELINE_CREATE_DERIVATIVE_BIT;
            ci.basePipelineIndex=-1;ci.basePipelineHandle=VK_NULL_HANDLE;
            VkPipeline extra{};
            auto rc=DEV(CreateComputePipelines)(d,cache,1,&ci,nullptr,&extra);
            if(rc!=VK_SUCCESS){++failures;record("relay_pipeline_error=%d",rc);return rc;}
            active->relay->passes.emplace(out[i],extra);
        }
#endif
        record("query_pipeline result=%d",r);
        if(r==VK_SUCCESS)active->pipelines.emplace(out[i],active->nextPipeline++);else ++failures;
    }else if(r==VK_SUCCESS && gpu_time::pool && gpu_time::detail){
        const auto id=active->nextOther++;
        active->otherPipelines.emplace(out[i],id);
        auto meta=active->moduleSizes.find(info[i].stage.module);
        record("detail_create id=%u bytes=%zu",id,meta==active->moduleSizes.end()?size_t(0):meta->second);
    }
    return r;
}
PROC(DestroyPipeline)(VkDevice d,VkPipeline p,const VkAllocationCallbacks *a)->void {
    DeviceScope scope(lookup(d));
    {std::lock_guard<std::mutex> guard(state);active->pipelines.erase(p);
     active->otherPipelines.erase(p);active->loggedOther.erase(p);}
#ifdef COMMAND_QUERY_RELAY
    {
        std::lock_guard<std::mutex> guard(state);
        auto &map=active->relay->passes;
        auto it=map.find(p);
        if(it!=map.end()){DEV(DestroyPipeline)(d,it->second,nullptr);map.erase(it);}
    }
#endif
    DEV(DestroyPipeline)(d,p,a);
}
PROC(BeginCommandBuffer)(VkCommandBuffer cb,const VkCommandBufferBeginInfo *info)->VkResult {
    DeviceScope scope(lookup(cb));
    if(active->enabled||active->observeQueries||active->orderScratch){std::lock_guard<std::mutex> guard(state);active->contexts.erase(cb);}
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(active->pages){std::lock_guard<std::mutex> guard(active->pages->lock);active->pages->bound.erase(cb);}
#endif
    return DEV(BeginCommandBuffer)(cb,info);
}
PROC(CmdBindPipeline)(VkCommandBuffer cb,VkPipelineBindPoint b,VkPipeline p)->void {
    DeviceScope scope(lookup(cb));
    if((active->enabled||active->observeQueries)&&b==VK_PIPELINE_BIND_POINT_COMPUTE) {
        std::lock_guard<std::mutex> guard(state);
        auto &ctx=active->contexts[cb];
        ctx.compute=p;
        // Track bindings, not just direct dispatch calls, so indirect
        // dispatches also participate in producer synchronization.
        if(active->historyAddress && active->pipelines.count(p))ctx.historyBound=true;
    }
    DEV(CmdBindPipeline)(cb,b,p);
}
PROC(CmdPushConstants)(VkCommandBuffer cb,VkPipelineLayout layout,VkShaderStageFlags flags,
                       uint32_t offset,uint32_t n,const void *data)->void {
    DeviceScope scope(lookup(cb));
    if(active->enabled&&(flags&VK_SHADER_STAGE_COMPUTE_BIT)) {
        std::lock_guard<std::mutex> guard(state);
        auto &p=active->contexts[cb].pushes;
        auto begin=static_cast<const unsigned char*>(data);
        if(!p.empty()&&p.back().layout==layout&&p.back().offset==offset&&p.back().data.size()==n)p.pop_back();
        p.push_back(Push{layout,flags,offset,{begin,begin+n}});
    }
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(active->pages&&(flags&VK_SHADER_STAGE_COMPUTE_BIT)&&offset==0&&n>=4){
        uint32_t index;std::memcpy(&index,data,4);active->pages->select(cb,layout,index);
    }
#endif
    DEV(CmdPushConstants)(cb,layout,flags,offset,n,data);
}
// Application AS dependencies refer to native build stages. Our builder and
// inline walker both access storage from compute. Translate both scopes.
VkPipelineStageFlags stages(VkPipelineStageFlags mask) {
    constexpr VkPipelineStageFlags native=VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR |
                                           VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR;
    return mask&native ? (mask&(active->auxiliary?~0u:~native))|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT : mask;
}
VkAccessFlags accessMask(VkAccessFlags bits) {
    constexpr VkAccessFlags read=VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    constexpr VkAccessFlags write=VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    // Access to the two representations shares a dependency. In the absence
    // of native rayQuery, AS_READ with a compute stage is invalid (06257).
    if(active->auxiliary)return (bits&~(read|write))|((bits&read)?VK_ACCESS_MEMORY_READ_BIT:0)|
                         ((bits&write)?VK_ACCESS_MEMORY_WRITE_BIT:0);
    return (bits&~(read|write)) | ((bits&read)?VK_ACCESS_SHADER_READ_BIT:0) |
           ((bits&write)?VK_ACCESS_SHADER_WRITE_BIT:0);
}
template<class T> const T *convertBarriers(uint32_t count,const T *src,std::vector<T> &copy) {
    for(uint32_t i=0;i<count;i++){
        auto from=accessMask(src[i].srcAccessMask),to=accessMask(src[i].dstAccessMask);
        if(from==src[i].srcAccessMask&&to==src[i].dstAccessMask)continue;
        if(copy.empty())copy.assign(src,src+count);
        copy[i].srcAccessMask=from;
        copy[i].dstAccessMask=to;
    }
    return copy.empty()?src:copy.data();
}
PROC(CmdPipelineBarrier)(VkCommandBuffer cb,VkPipelineStageFlags from,VkPipelineStageFlags to,
    VkDependencyFlags flags,uint32_t n,const VkMemoryBarrier *memory,uint32_t nb,
    const VkBufferMemoryBarrier *buffers,uint32_t ni,const VkImageMemoryBarrier *images)->void {
    DeviceScope scope(lookup(cb));
    std::vector<VkMemoryBarrier> m;
    std::vector<VkBufferMemoryBarrier> b;
    std::vector<VkImageMemoryBarrier> v;
    if(active->enabled){
        from=stages(from);to=stages(to);
        memory=convertBarriers(n,memory,m);
        buffers=convertBarriers(nb,buffers,b);
        images=convertBarriers(ni,images,v);
    }
#ifdef COMMAND_DESCRIPTOR_PAGES
    std::vector<VkImageMemoryBarrier> scaled;
    if(active->pages&&active->pages->compact&&ni){
        active->pages->barriers(cb,from,to,flags,scaled,ni,images);
        ni=uint32_t(scaled.size());images=scaled.data();
    }
#endif
    DEV(CmdPipelineBarrier)(cb,from,to,flags,n,memory,nb,buffers,ni,images);
}
PROC(CmdDispatch)(VkCommandBuffer cb,uint32_t x,uint32_t y,uint32_t z)->void {
    DeviceScope scope(lookup(cb));
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(active->pages&&active->pages->compact){
        std::lock_guard<std::mutex> g(active->pages->lock);
        auto &shrink=active->pages->shrink;
        if(shrink.count(cb)){
            uint32_t scale=1u<<shrink.at(cb);
            x=(x+scale-1)/scale;y=(y+scale-1)/scale;shrink.erase(cb);
        }
    }
#endif
    uint32_t group=0;
    if(active->enabled||active->observeQueries) {
        std::lock_guard<std::mutex> guard(state);
        auto p=active->pipelines.find(active->contexts[cb].compute);
        if(p!=active->pipelines.end()) {
#ifdef COMMAND_QUERY_RELAY
            active->relay->dispatch(cb,p->first,active->relay->passes.at(p->first),p->second,x,y,z);
#endif
            group=gpu_time::query+p->second;
            if(active->timeline)active->timeline->query();
            if(++dispatches==1)record("first_query_grid=%ux%ux%u",x,y,z);
        }else if(gpu_time::sampleCompute()){
            auto handle=active->contexts[cb].compute;
            auto other=active->otherPipelines.find(handle);
            if(other!=active->otherPipelines.end()){
                group=gpu_time::auxiliary+other->second;
                if(active->loggedOther.insert(handle).second)
                    record("detail_grid id=%u first=%ux%ux%u",other->second,x,y,z);
            }else{++failures;record("profile_error=untracked_compute");}
        }
    }
    if(group&&gpu_time::pool){
        gpu_time::Scope sample(cb,group);
        DEV(CmdDispatch)(cb,x,y,z);
    }else DEV(CmdDispatch)(cb,x,y,z);
}
PROC(CmdTraceRaysKHR)(VkCommandBuffer cb,const VkStridedDeviceAddressRegionKHR *r,
                      const VkStridedDeviceAddressRegionKHR *m,const VkStridedDeviceAddressRegionKHR *h,
                      const VkStridedDeviceAddressRegionKHR *c,uint32_t x,uint32_t y,uint32_t z)->void {
    DeviceScope scope(lookup(cb));
    if(++traces==1)record("first_vendor_grid=%ux%ux%u",x,y,z);
    if(active->enabled&&!active->auxiliary){++failures;record("mixed_backend_error=1");return;}
    DEV(CmdTraceRaysKHR)(cb,r,m,h,c,x,y,z);
}
// Transfer and raster submissions do not access ray history. Freeze
// before any second query producer starts. Writes to the active bank are
// atomic and readers only use the other bank.
static void historyProducer(VkQueue q,VkCommandBuffer cb) {
    {
        std::lock_guard<std::mutex> guard(state);
        auto it=active->contexts.find(cb);
        if(it==active->contexts.end()||!it->second.historyBound)return;
    }
    std::lock_guard<std::mutex> lock(active->historyLock);
    if(!active->producer){
        active->producer=q;
        record("temporal_producer=1");
    }
    if(active->producer!=q&&!active->historyFrozen){
        active->historyFrozen=true;
        record("temporal_frozen queues=multiple");
    }
}
#ifdef COMMAND_TEMPORAL
PROC(CmdExecuteCommands)(VkCommandBuffer cb,uint32_t n,const VkCommandBuffer *children)->void {
    DeviceScope scope(lookup(cb));
    if(active->historyAddress && n){
        std::lock_guard<std::mutex> guard(state);
        // Conservatively include all secondary command buffers.
        active->contexts[cb].historyBound=true;
    }
    DEV(CmdExecuteCommands)(cb,n,children);
}
static void historySubmit2(VkQueue q,uint32_t n,const VkSubmitInfo2 *p) {
    if(active->historyAddress)for(uint32_t i=0;i<n;++i)
        for(uint32_t j=0;j<p[i].commandBufferInfoCount;++j)
            historyProducer(q,p[i].pCommandBufferInfos[j].commandBuffer);
}
PROC(QueueSubmit2)(VkQueue q,uint32_t n,const VkSubmitInfo2 *p,VkFence f)->VkResult {
    DeviceScope scope(lookup(q));
    historySubmit2(q,n,p);
    auto send=DEV(QueueSubmit2);
    return send?send(q,n,p,f):VK_ERROR_EXTENSION_NOT_PRESENT;
}
PROC(QueueSubmit2KHR)(VkQueue q,uint32_t n,const VkSubmitInfo2 *p,VkFence f)->VkResult {
    DeviceScope scope(lookup(q));
    historySubmit2(q,n,p);
    auto send=DEV(QueueSubmit2KHR);
    return send?send(q,n,p,f):VK_ERROR_EXTENSION_NOT_PRESENT;
}
#endif
PROC(QueueSubmit)(VkQueue q,uint32_t n,const VkSubmitInfo *p,VkFence f)->VkResult {
    DeviceScope scope(lookup(q));
    if(active->historyAddress)for(uint32_t i=0;i<n;++i)
        for(uint32_t j=0;j<p[i].commandBufferCount;++j)
            historyProducer(q,p[i].pCommandBuffers[j]);
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(active->pages&&active->pages->bad.load()){
        record("page_submit_blocked=1");return VK_ERROR_INITIALIZATION_FAILED;
    }
#endif
    auto r=DEV(QueueSubmit)(q,n,p,f);
    if(r==VK_SUCCESS)++submits;
    else if(!failures++)record("submit_error=%d",r);
    return r;
}
void report(const char *tag) {
    record("%s modules=%llu builds=%llu tlas=%llu dispatches=%llu vendor=%llu submits=%llu presents=%llu errors=%llu",
        tag,(unsigned long long)modules.load(),(unsigned long long)builds.load(),(unsigned long long)topBuilds.load(),
        (unsigned long long)dispatches.load(),(unsigned long long)traces.load(),(unsigned long long)submits.load(),
        (unsigned long long)presents.load(),(unsigned long long)failures.load());
}
#ifdef COMMAND_X11_PREVIEW
#ifdef COMMAND_X11_SHM
PROC(DestroySwapchainKHR)(VkDevice d,VkSwapchainKHR chain,const VkAllocationCallbacks *a)->void {
    DeviceScope scope(lookup(d));
    if(active->pages && chain && chain==active->pages->preview.chain)
        active->pages->releasePreview(d);
    DEV(DestroySwapchainKHR)(d,chain,a);
}
#endif
PROC(CreateSwapchainKHR)(VkDevice d, const VkSwapchainCreateInfoKHR *ci,
                         const VkAllocationCallbacks *allocator, VkSwapchainKHR *out)->VkResult {
    DeviceScope scope(lookup(d));
    auto create = DEV(CreateSwapchainKHR);
    if (!create) return VK_ERROR_EXTENSION_NOT_PRESENT;
    // A window renderer can legitimately request color-attachment usage
    // alone. Only the private X11 copy path also needs a transfer source.
    const bool preview = active->pages && want("COMMAND_QUERY_HEADLESS") &&
        want("COMMAND_QUERY_X11_PREVIEW") && ci->surface == previewTarget.surface;
    VkSwapchainCreateInfoKHR copy;
    if (preview && !(ci->imageUsage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) &&
        !(ci->flags & VK_SWAPCHAIN_CREATE_PROTECTED_BIT_KHR)) {
        VkSurfaceCapabilitiesKHR caps{};
        VkFormatProperties format{};
        auto query = INST(GetPhysicalDeviceSurfaceCapabilitiesKHR);
        INST(GetPhysicalDeviceFormatProperties)(active->card, ci->imageFormat, &format);
        if (!query || query(active->card, ci->surface, &caps) != VK_SUCCESS ||
            !(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) ||
            !(format.optimalTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT))
            return VK_ERROR_FORMAT_NOT_SUPPORTED;
        copy = *ci;
        copy.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        ci = &copy;
        record("preview_transfer_src=enabled");
    }
    auto r = create(d, ci, allocator, out);
    if (r == VK_SUCCESS && preview)
        active->pages->preparePreview(d, *ci, *out);
#ifdef COMMAND_X11_SHM
    if (r == VK_SUCCESS && active->pages && active->pages->nativeRate)
        record("native_swapchain w=%u h=%u mode=%u", ci->imageExtent.width, ci->imageExtent.height,
               unsigned(ci->presentMode));
#endif
    return r;
}
#endif
PROC(QueuePresentKHR)(VkQueue q,const VkPresentInfoKHR *p)->VkResult {
    DeviceScope scope(lookup(q));
    bool idle=false;
#ifdef COMMAND_DESCRIPTOR_PAGES
    PageDevice::PostWait post;
#endif
#ifdef COMMAND_X11_PREVIEW
    VkPresentInfoKHR adjusted;
    if (active->pages && active->pages->preview.chain && !active->pages->previewFailed && !active->pages->bad) {
        auto before=active->pages->previewFrames;
        adjusted=*p;
        active->pages->displayPreview(q, adjusted, post);
        p=&adjusted;
        idle=!active->pages->preview.pending && active->pages->previewFrames!=before;
    }
#endif
    auto r=DEV(QueuePresentKHR)(q,p);
    if(r==VK_SUCCESS||r==VK_SUBOPTIMAL_KHR){
        if(active->timeline)active->timeline->present(p->swapchainCount,p->pSwapchains);
        auto n=++presents;
        // Only one queue may feed these banks. Preview already completed
        // QueueWaitIdle on the copy, otherwise synchronize before rotation.
        if(active->historyAddress){
            std::unique_lock<std::mutex> lock(active->historyLock);
            if(!idle && q==active->producer && !active->historyFrozen){
                // Other queues may need to submit dependencies. Recheck
                // the producer after waiting without the history lock.
                lock.unlock();
                if(DEV(QueueWaitIdle)(q)!=VK_SUCCESS){++failures;return VK_ERROR_DEVICE_LOST;}
                lock.lock();
            }
            if(q==active->producer && !active->historyFrozen){
                auto frame=++active->counts[0];
                if(frame==1)record("temporal_rotation=1");
                // Flush old entries before an eleven-bit frame tag repeats.
                if(!(frame&2047u))std::fill_n(active->counts+16,2*262144,0u);
            }
        }
#ifdef COMMAND_DESCRIPTOR_PAGES
        if(active->pages)active->pages->pace(post,p->swapchainCount==1);
#endif
#if defined(COMMAND_QUERY_SNAPSHOT) && !defined(COMMAND_QUERY_RELAY)
        auto &s=active->snapshot;
        if(s.target&&active->counts&&s.frame<s.target){
            if(DEV(DeviceWaitIdle)(active->device)!=VK_SUCCESS){++failures;return VK_ERROR_DEVICE_LOST;}
            if(active->counts[0]&&++s.frame==s.target) {
                try { s.save(active->counts); }
                catch(const std::exception &e){record("snapshot_error=%s",e.what());++failures;}
                active->counts[2]=0;
            }
            if(s.frame+1==s.target)active->counts[2]=QuerySnapshot::limit;
            active->counts[0]=active->counts[1]=0;
        }
#endif
        if(n==1||n%128==0) {
            if(active->statsAddress && n%128==0 && DEV(DeviceWaitIdle)(active->device)==VK_SUCCESS)
                record("gpu presents=%llu rays=%u commits=%u",(unsigned long long)n,active->counts[0],active->counts[1]);
            report("progress");
        }
#ifdef _WIN32
        if(capture.active&&!capture.arrive()){record("capture_error=timeout");++failures;}
#endif
    }else if(r!=VK_ERROR_OUT_OF_DATE_KHR&&!failures++)record("present_error=%d",r);
    return r;
}
#ifdef COMMAND_ZERO_MEMORY_EXT
PROC(AllocateMemory)(VkDevice d,const VkMemoryAllocateInfo *info,
                     const VkAllocationCallbacks *a,VkDeviceMemory *out)->VkResult {
    DeviceScope scope(lookup(d));
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(active->pages){
        bool virtualImage=pendingImage;pendingImage=false;
        if(virtualImage&&!info->pNext&&info->allocationSize>=(8ull<<20))
            return active->pages->reserve(*info,a,out);
        auto p=chain<const VkMemoryAllocateFlagsInfo>(info->pNext,VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO);
        if(!p||p==info->pNext){
            auto request=*info;
            VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,info->pNext};
            if(p)flags=*p;
            flags.flags|=VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;request.pNext=&flags;
            auto r=DEV(AllocateMemory)(d,&request,a,out);
            record("memory_request bytes=%llu type=%u result=%d",(unsigned long long)info->allocationSize,info->memoryTypeIndex,int(r));
            return r;
        }
    }
#endif
    // Respect all caller chains, including imported and external memory.
    if(!active->clearMemory||info->pNext)return DEV(AllocateMemory)(d,info,a,out);
    VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
    flags.flags=VK_MEMORY_ALLOCATE_ZERO_INITIALIZE_BIT_EXT;
    auto request=*info;
    request.pNext=&flags;
    auto r=DEV(AllocateMemory)(d,&request,a,out);
    if(r==VK_SUCCESS)++active->cleared;
    return r;
}
#endif
PROC(DestroyDevice)(VkDevice d,const VkAllocationCallbacks *a)->void {
    DeviceScope scope(lookup(d));
#ifdef COMMAND_QUERY_RELAY
    if(active->relay){
        DEV(DeviceWaitIdle)(d);
        active->relay->finish(active);
    }
#endif
    if(active->counts){
#ifndef COMMAND_QUERY_RELAY
        auto r=DEV(DeviceWaitIdle)(d);
        if(r==VK_SUCCESS && active->historyAddress)
            record("temporal_end frames=%u sampled=128 accepted=%u retries=%u stored=%u",
                   active->counts[0],active->counts[1],active->counts[2],active->counts[3]);
        else if(r==VK_SUCCESS)record("gpu rays=%u commits=%u",active->counts[0],active->counts[1]);
        else ++failures;
#ifdef COMMAND_NODE_METRICS
        if(r==VK_SUCCESS && !active->historyAddress){
            record("node_sample stride=251 rays=%u pruned=%u",active->counts[2],active->counts[3]);
            for(unsigned i=0;i<=128;++i)if(active->counts[4+i])
                record("node_lanes active=%u visits=%u",i,active->counts[4+i]);
        }
#endif
#ifdef COMMAND_COMPACT_BVH
        if(r==VK_SUCCESS)record("compact_bvh=1 sampled_pairs=%u",active->counts[2]);
#endif

#endif
        DEV(UnmapMemory)(d,active->counterMemory);
    }
    if(active->counter)DEV(DestroyBuffer)(d,active->counter,nullptr);
    if(active->counterMemory)DEV(FreeMemory)(d,active->counterMemory,nullptr);
    gpu_time::finish();active->nextPipeline=0;
    if(auto count=order::first.exchange(0))record("first_sorted_blas=%u",count);
    record("sorted_builds=%llu ordering_dispatches=%llu",(unsigned long long)order::sorts.exchange(0),
           (unsigned long long)order::dispatches.exchange(0));
    command_bvh_finish(d,&active->api);
#ifdef _WIN32
    if(capture.active){
        record("paired_presents=%u release_ms_hash=%llu late=%u",capture.count,capture.releaseHash,capture.late);
        capture.finish();
    }
#endif
#ifdef COMMAND_ZERO_MEMORY_EXT
    if(active->clearMemory)record("zero_initialized=%u",active->cleared.load());
#endif
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(active->pages)active->pages->close(d);
#endif
    if(active->timeline)active->timeline->finish(record);
    report("summary");
    auto key=dispatchKey(d);
    DEV(DestroyDevice)(d,a);
    std::lock_guard<std::mutex> lock(deviceLock);
    devices.erase(key);
}
#define ROUTE(n)                                                                                           \
    if (!std::strcmp(name, "vk" #n))                                                                       \
    return reinterpret_cast<PFN_vkVoidFunction>(&n)
static PFN_vkVoidFunction route(const char *name) {
#ifdef COMMAND_ZERO_MEMORY_EXT
    ROUTE(AllocateMemory);
#endif
    ROUTE(DestroyDevice);
    ROUTE(QueueSubmit);
#ifdef COMMAND_TEMPORAL
    if(want("COMMAND_QUERY_TEMPORAL")){
        ROUTE(CmdExecuteCommands);
        ROUTE(QueueSubmit2);
        ROUTE(QueueSubmit2KHR);
    }
#endif
    ROUTE(QueuePresentKHR);
#ifdef COMMAND_X11_PREVIEW
    if (want("COMMAND_QUERY_NATIVE_PACING") && !want("COMMAND_QUERY_HEADLESS")){
        ROUTE(CreateSwapchainKHR);
    }
    if (want("COMMAND_QUERY_X11_PREVIEW") && want("COMMAND_QUERY_HEADLESS")){
        ROUTE(CreateSwapchainKHR);
#ifdef COMMAND_X11_SHM
        ROUTE(DestroySwapchainKHR);
#endif
    }
#endif
    ROUTE(CmdTraceRaysKHR);
    ROUTE(CmdBuildAccelerationStructuresKHR);
    ROUTE(GetAccelerationStructureBuildSizesKHR);
    ROUTE(GetAccelerationStructureDeviceAddressKHR);
    ROUTE(CreateAccelerationStructureKHR);
    ROUTE(DestroyAccelerationStructureKHR);
    ROUTE(DebugMarkerSetObjectNameEXT);
    ROUTE(SetDebugUtilsObjectNameEXT);
    ROUTE(CreateQueryPool);
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(want("COMMAND_QUERY_PAGES")){
        if(want("COMMAND_QUERY_WIDE_STORAGE")){
            ROUTE(CmdCopyImageToBuffer);ROUTE(CmdCopyImage);
            ROUTE(CmdCopyImage2);ROUTE(CmdCopyImageToBuffer2);ROUTE(CmdCopyBufferToImage2);
            if(!std::strcmp(name,"vkCmdCopyImage2KHR"))return reinterpret_cast<PFN_vkVoidFunction>(&CmdCopyImage2);
            if(!std::strcmp(name,"vkCmdCopyImageToBuffer2KHR"))return reinterpret_cast<PFN_vkVoidFunction>(&CmdCopyImageToBuffer2);
            if(!std::strcmp(name,"vkCmdCopyBufferToImage2KHR"))return reinterpret_cast<PFN_vkVoidFunction>(&CmdCopyBufferToImage2);
        }
        ROUTE(GetImageMemoryRequirements);ROUTE(BindImageMemory);
        ROUTE(BindImageMemory2);ROUTE(DestroyImage);ROUTE(BindBufferMemory);
        ROUTE(FreeMemory);ROUTE(MapMemory);ROUTE(UnmapMemory);ROUTE(CmdCopyBufferToImage);ROUTE(CmdBlitImage);
        if(!std::strcmp(name,"vkBindImageMemory2KHR"))return reinterpret_cast<PFN_vkVoidFunction>(&BindImageMemory2);
        ROUTE(CreateImage);ROUTE(CreateImageView);ROUTE(CreateSampler);ROUTE(CmdBindDescriptorSets);
    }
#endif
    ROUTE(CreateBuffer);
    ROUTE(CreateDescriptorSetLayout);
    ROUTE(CreateDescriptorPool);
    ROUTE(AllocateDescriptorSets);
    ROUTE(UpdateDescriptorSets);
    ROUTE(CmdPushDescriptorSetKHR);
    ROUTE(CreateShaderModule);
    ROUTE(DestroyShaderModule);
    ROUTE(CreateComputePipelines);
    ROUTE(DestroyPipeline);
    ROUTE(BeginCommandBuffer);
    ROUTE(CmdBindPipeline);
    ROUTE(CmdPushConstants);
    ROUTE(CmdPipelineBarrier);
    ROUTE(CmdDispatch);
    return nullptr;
}
PROC(GetDeviceProcAddr)(VkDevice d, const char *name)->PFN_vkVoidFunction {
    ROUTE(GetDeviceProcAddr);
    if (auto f = route(name))
        return f;
    auto *owner=lookup(d);
    return owner?owner->next(d,name):nullptr;
}
PROC(GetInstanceProcAddr)(VkInstance i, const char *name)->PFN_vkVoidFunction {
    ROUTE(GetInstanceProcAddr);
    ROUTE(GetDeviceProcAddr);
    ROUTE(CreateInstance);
    ROUTE(DestroyInstance);
#ifdef COMMAND_DESCRIPTOR_PAGES
    if(want("COMMAND_QUERY_HEADLESS")&&(!std::strcmp(name,"vkCreateXlibSurfaceKHR")||!std::strcmp(name,"vkCreateXcbSurfaceKHR")))
        return reinterpret_cast<PFN_vkVoidFunction>(&offscreenSurface);
#endif
    ROUTE(CreateDevice);
    ROUTE(EnumerateDeviceExtensionProperties);
#ifdef COMMAND_DEVICE_BUILD
    ROUTE(GetPhysicalDeviceProperties2);
    if(!std::strcmp(name,"vkGetPhysicalDeviceProperties2KHR"))
        return reinterpret_cast<PFN_vkVoidFunction>(&GetPhysicalDeviceProperties2);
#endif
    ROUTE(GetPhysicalDeviceFormatProperties);
    ROUTE(GetPhysicalDeviceFormatProperties2);
    if(!std::strcmp(name,"vkGetPhysicalDeviceFormatProperties2KHR"))
        return reinterpret_cast<PFN_vkVoidFunction>(&GetPhysicalDeviceFormatProperties2);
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

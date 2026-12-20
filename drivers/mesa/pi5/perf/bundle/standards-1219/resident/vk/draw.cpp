#include "vkt-api.h"
#include <array>
#include <fstream>
#include <string>
#include <vector>

namespace {
void require(bool ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "PROBE_REFUSED %s\n", what);
        exit(2);
    }
}
void check(VkResult r, const char *call) {
    if (r != VK_SUCCESS) {
        fprintf(stderr, "PROBE_VK_ERROR call=%s result=%d\n", call, int(r));
        exit(3);
    }
}
#define VK(call) check((call), #call)
template<class T> T init(VkStructureType type) {
    T v{};
    v.sType = type;
    return v;
}
template<class T> T load(const vkt &t, const char *name) {
    auto fn = reinterpret_cast<T>(t.gipa(t.inst, name));
    require(fn != nullptr, name);
    return fn;
}
#define LOAD(name) t.name = load<PFN_##name>(t, #name)
void open_device(vkt &t, const char *icd, bool partial, bool sampled) {
    const char *shim = getenv("LD_PRELOAD");
    require(!getenv("VKT_GPU") && shim && !strpbrk(shim, ": \t\n") &&
            std::string(shim).find("libv3d_noop_drm_shim.so") != std::string::npos &&
            dlopen(shim, RTLD_NOW | RTLD_NOLOAD), "requires preloaded no-device V3D shim and unset VKT_GPU");
    t.lib = dlopen(icd, RTLD_NOW | RTLD_LOCAL);
    if (!t.lib) require(false, dlerror());
    using Negotiate = VkResult (*)(uint32_t *);
    auto negotiate = reinterpret_cast<Negotiate>(dlsym(t.lib, "vk_icdNegotiateLoaderICDInterfaceVersion"));
    uint32_t version = 5;
    if (negotiate) VK(negotiate(&version));
    t.gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(t.lib, "vk_icdGetInstanceProcAddr"));
    require(t.gipa, "vk_icdGetInstanceProcAddr");
    LOAD(vkCreateInstance);
    auto app = init<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
    app.apiVersion = VK_API_VERSION_1_4;
    auto instance = init<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
    instance.pApplicationInfo = &app;
    VK(t.vkCreateInstance(&instance, nullptr, &t.inst));
    LOAD(vkEnumeratePhysicalDevices);
    LOAD(vkGetPhysicalDeviceProperties);
    LOAD(vkGetPhysicalDeviceFeatures2);
    LOAD(vkCreateDevice);
    LOAD(vkDestroyDevice);
    LOAD(vkCreatePipelineLayout);
    LOAD(vkCreateShaderModule);
    LOAD(vkCreateDescriptorSetLayout);
    LOAD(vkCreateComputePipelines);
    LOAD(vkDestroyPipeline);
    uint32_t count = 1;
    VK(t.vkEnumeratePhysicalDevices(t.inst, &count, &t.pd));
    require(count == 1, "expected one device");
    t.vkGetPhysicalDeviceProperties(t.pd, &t.props);
    require(strncmp(t.props.deviceName, "V3D", 3) == 0 && t.props.apiVersion >= VK_API_VERSION_1_4,
            "expected V3D Vulkan 1.4");
    auto capture = init<VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR>(
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR);
    auto di = init<VkPhysicalDeviceDescriptorIndexingFeatures>(
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES);
    di.pNext = &capture;
    auto features = init<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
    features.pNext = &di;
    t.vkGetPhysicalDeviceFeatures2(t.pd, &features);
    require(features.features.vertexPipelineStoresAndAtomics && features.features.shaderStorageImageArrayDynamicIndexing && di.runtimeDescriptorArray &&
            di.shaderStorageTexelBufferArrayDynamicIndexing && capture.pipelineExecutableInfo &&
            di.descriptorBindingStorageImageUpdateAfterBind && di.descriptorBindingStorageTexelBufferUpdateAfterBind,
            "requires dynamic and runtime arrays, UAB and executable capture");
    if (partial) require(di.descriptorBindingPartiallyBound, "partially bound support");
    if (sampled) require(di.descriptorBindingSampledImageUpdateAfterBind &&
                         di.descriptorBindingUniformTexelBufferUpdateAfterBind,
                         "sampled image and uniform texel buffer UAB");
    float priority = 1;
    auto queue = init<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    const char *ext = VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME;
    auto info = init<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
    info.pNext = &features;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queue;
    info.enabledExtensionCount = 1;
    info.ppEnabledExtensionNames = &ext;
    VK(t.vkCreateDevice(t.pd, &info, nullptr, &t.dev));
}
VkShaderModule shader(const vkt &t, const char *name) {
    const auto path = std::string(t.spv_dir) + "/" + name + ".spv";
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = in.tellg();
    require(size >= 20 && size <= 1 << 20 && size % 4 == 0, path.c_str());
    std::vector<uint32_t> code(size / 4);
    in.seekg(0);
    in.read(reinterpret_cast<char *>(code.data()), size);
    require(in.good() && code.front() == 0x07230203u, path.c_str());
    auto ci = init<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    ci.pCode = code.data();
    ci.codeSize = size;
    VkShaderModule out{};
    VK(t.vkCreateShaderModule(t.dev, &ci, nullptr, &out));
    return out;
}

#include "draw.hpp"
} // namespace

int main(int argc, char **argv) {
    require(argc == 3, "draw ICD SPV_DIR");
    vkt t{};
    t.spv_dir = argv[2];
    open_device(t, argv[1], true, true);
#define CALL(fn) load<PFN_##fn>(t, #fn)
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    auto rp = init<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
    rp.subpassCount = 1;
    rp.pSubpasses = &sub;
    VkRenderPass pass{};
    VK(CALL(vkCreateRenderPass)(t.dev, &rp, nullptr, &pass));
    auto fb = init<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
    fb.renderPass = pass;
    fb.width = fb.height = 16;
    fb.layers = 1;
    VkFramebuffer frame{};
    VK(CALL(vkCreateFramebuffer)(t.dev, &fb, nullptr, &frame));
    constexpr auto stage = VK_SHADER_STAGE_VERTEX_BIT;
    VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 3, stage, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, stage, nullptr},
        {2, VK_DESCRIPTOR_TYPE_SAMPLER, 3, stage, nullptr}
    };
    auto bf = init<VkDescriptorSetLayoutBindingFlagsCreateInfo>(
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO);
    bf.bindingCount = 3;
    auto ds = init<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    ds.bindingCount = 3;
    ds.pBindings = bindings;
    ds.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    ds.pNext = &bf;
    const VkPushConstantRange push{stage, 0, 8};
    auto l = init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    l.setLayoutCount = l.pushConstantRangeCount = 1;
    l.pPushConstantRanges = &push;
    auto vi = init<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    auto ia = init<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    ia.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    auto rs = init<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    rs.rasterizerDiscardEnable = VK_TRUE;
    rs.lineWidth = 1.0f;
    auto vs = init<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    vs.stage = stage;
    vs.pName = "main";
    auto info = init<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    info.stageCount = 1;
    info.pStages = &vs;
    info.pVertexInputState = &vi;
    info.pInputAssemblyState = &ia;
    info.pRasterizationState = &rs;
    info.renderPass = pass;
    puts("SPLIT_BEGIN");
    constexpr VkDescriptorBindingFlags partial = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
    constexpr VkDescriptorBindingFlags update = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
    for (auto name : {"draw00", "draw02", "draw20", "draw22"}) {
        vs.module = shader(t, name);
        for (auto image : {update, update | partial}) for (auto sampler : {0u, partial}) {
            VkDescriptorBindingFlags flags[] = {image, 0, sampler};
            bf.pBindingFlags = flags;
            VkDescriptorSetLayout set{};
            VK(t.vkCreateDescriptorSetLayout(t.dev, &ds, nullptr, &set));
            l.pSetLayouts = &set;
            VK(t.vkCreatePipelineLayout(t.dev, &l, nullptr, &info.layout));
            VkPipeline pipeline{};
            VK(CALL(vkCreateGraphicsPipelines)(t.dev, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline));
            record_sample(t, pipeline, info.layout, set, image, sampler, pass, frame);
            t.vkDestroyPipeline(t.dev, pipeline, nullptr);
            CALL(vkDestroyPipelineLayout)(t.dev, info.layout, nullptr);
            CALL(vkDestroyDescriptorSetLayout)(t.dev, set, nullptr);
        }
        CALL(vkDestroyShaderModule)(t.dev, vs.module, nullptr);
    }
    CALL(vkDestroyFramebuffer)(t.dev, frame, nullptr);
    CALL(vkDestroyRenderPass)(t.dev, pass, nullptr);
    t.vkDestroyDevice(t.dev, nullptr);
    CALL(vkDestroyInstance)(t.inst, nullptr);
    puts("DRAW_PASS pipelines=16 mock_submissions=32");
    puts("OFFLINE_COMPILE_OK");
}

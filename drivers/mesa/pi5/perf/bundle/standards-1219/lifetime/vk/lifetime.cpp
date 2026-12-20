// SPDX-License-Identifier: MIT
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
    require(features.features.shaderUniformBufferArrayDynamicIndexing &&
            features.features.shaderStorageBufferArrayDynamicIndexing &&
            di.descriptorBindingUniformBufferUpdateAfterBind &&
            di.descriptorBindingStorageBufferUpdateAfterBind &&
            features.features.shaderStorageImageArrayDynamicIndexing && di.runtimeDescriptorArray &&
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

std::string assembly(const vkt &t, VkPipeline pipeline) {
    auto get = load<PFN_vkGetPipelineExecutableInternalRepresentationsKHR>(
        t, "vkGetPipelineExecutableInternalRepresentationsKHR");
    auto info = init<VkPipelineExecutableInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR);
    info.pipeline = pipeline;
    uint32_t n = 0;
    VK(get(t.dev, &info, &n, nullptr));
    require(n == 2, "expected NIR and QPU");
    std::vector<VkPipelineExecutableInternalRepresentationKHR> rows(n,
        init<VkPipelineExecutableInternalRepresentationKHR>(
            VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INTERNAL_REPRESENTATION_KHR));
    VK(get(t.dev, &info, &n, rows.data()));
    std::vector<std::vector<char>> text(n);
    for (unsigned i = 0; i < n; ++i) {
        require(rows[i].isText && rows[i].dataSize > 1 && rows[i].dataSize < (1 << 22), "IR size");
        text[i].resize(rows[i].dataSize);
        rows[i].pData = text[i].data();
    }
    VK(get(t.dev, &info, &n, rows.data()));
    std::string qpu;
    for (unsigned i = 0; i < n; ++i) {
        require(text[i].back() == 0 && strlen(text[i].data()) + 1 == text[i].size(), "IR termination");
        if (!strncmp(rows[i].name, "QPU (", 5))
            qpu = text[i].data();
    }
    require(!qpu.empty(), "QPU absent");
    return qpu;
}

void run(const vkt &t, unsigned kind, unsigned slot, unsigned mode) {
    constexpr auto stage = VK_SHADER_STAGE_COMPUTE_BIT;
    constexpr VkDescriptorType types[] = {
        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER
    };
    constexpr VkBufferUsageFlags usage[] = {
        VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT, VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT
    };
    const auto type = types[kind];
    const bool texel = kind >= 2;
    const std::string name = "kind" + std::to_string(kind);
    VkDescriptorSetLayoutBinding bindings[] = {
        {0, type, 3, stage, nullptr}, {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, stage, nullptr}
    };
    VkDescriptorBindingFlags flags[] = {mode, 0};
    printf("BUFFER kind=%u slot=%u flags=%u\n", kind, slot, mode);
    VkDescriptorBindingFlags combined = 0;
    for (auto flag : flags) combined |= flag;
    auto bf = init<VkDescriptorSetLayoutBindingFlagsCreateInfo>(
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO);
    bf.bindingCount = 2;
    bf.pBindingFlags = flags;
    auto ds = init<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    ds.bindingCount = 2;
    ds.pBindings = bindings;
    if (combined & VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT) ds.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    if (combined) ds.pNext = &bf;
    VkDescriptorSetLayout set{};
    VK(t.vkCreateDescriptorSetLayout(t.dev, &ds, nullptr, &set));
    const VkPushConstantRange push{stage, 0, 8};
    auto l = init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    l.setLayoutCount = l.pushConstantRangeCount = 1;
    l.pSetLayouts = &set;
    l.pPushConstantRanges = &push;
    VkPipelineLayout layout{};
    VK(t.vkCreatePipelineLayout(t.dev, &l, nullptr, &layout));
    auto p = init<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
    p.layout = layout;
    p.flags = VK_PIPELINE_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_KHR;
    p.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    p.stage.stage = stage;
    p.stage.module = shader(t, name.c_str());
    p.stage.pName = "main";
    VkPipeline pipeline{};
    VK(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &p, nullptr, &pipeline));
#define CALL(fn) load<PFN_##fn>(t, #fn)
    require(std::ifstream("/dev/dri").fail(), "no render devices expected");
    auto allocate = [&](VkMemoryRequirements req) {
        auto m = init<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        require(req.memoryTypeBits != 0, "memory type");
        m.allocationSize = req.size;
        m.memoryTypeIndex = __builtin_ctz(req.memoryTypeBits);
        VkDeviceMemory mem{};
        VK(CALL(vkAllocateMemory)(t.dev, &m, nullptr, &mem));
        return mem;
    };
    const auto qpu = assembly(t, pipeline);
    fwrite(qpu.data(), 1, qpu.size(), stderr);
    fputs("---\n", stderr);
    VkBuffer buffers[3]{};
    VkBufferView views[2]{};
    VkDeviceMemory memory[3]{};
    VkDescriptorBufferInfo info[3]{};
    for (unsigned i = 0; i < 3; ++i) {
        auto bi = init<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        bi.size = 256;
        bi.usage = i == 2 ? usage[1] : usage[kind];
        VK(CALL(vkCreateBuffer)(t.dev, &bi, nullptr, &buffers[i]));
        VkMemoryRequirements req{};
        CALL(vkGetBufferMemoryRequirements)(t.dev, buffers[i], &req);
        memory[i] = allocate(req);
        VK(CALL(vkBindBufferMemory)(t.dev, buffers[i], memory[i], 0));
        info[i] = {buffers[i], 0, 256};
        if (i < 2 && texel) {
            auto vi = init<VkBufferViewCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO);
            vi.buffer = buffers[i];
            vi.format = VK_FORMAT_R32_SINT;
            vi.range = 256;
            VK(CALL(vkCreateBufferView)(t.dev, &vi, nullptr, &views[i]));
        }
    }
    VkDescriptorPoolSize sizes[] = {{type, 3}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}};
    auto pool_info = init<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    pool_info.flags = combined & VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT ?
        VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT : 0;
    pool_info.maxSets = 1;
    pool_info.pPoolSizes = sizes;
    pool_info.poolSizeCount = 2;
    VkDescriptorPool pool{};
    VK(CALL(vkCreateDescriptorPool)(t.dev, &pool_info, nullptr, &pool));
    auto ai = init<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    ai.descriptorPool = pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &set;
    VkDescriptorSet descriptors{};
    VK(CALL(vkAllocateDescriptorSets)(t.dev, &ai, &descriptors));
    const bool partial = mode & VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
    const bool late = mode & VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
    auto w = init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    w.dstSet = descriptors;
    w.dstBinding = 1;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w.pBufferInfo = &info[2];
    CALL(vkUpdateDescriptorSets)(t.dev, 1, &w, 0, nullptr);
    w.dstBinding = 0;
    w.descriptorType = type;
    w.dstArrayElement = partial ? slot : 0;
    w.descriptorCount = partial ? 1 : 3;
    std::array<VkBufferView, 3> v{};
    std::array<VkDescriptorBufferInfo, 3> b{};
    b.fill(info[0]);
    if (texel) v.fill(views[0]);
    w.pBufferInfo = texel ? nullptr : b.data();
    w.pTexelBufferView = texel ? v.data() : nullptr;
    CALL(vkUpdateDescriptorSets)(t.dev, 1, &w, 0, nullptr);
    auto pi = init<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    VkCommandPool commands{};
    VK(CALL(vkCreateCommandPool)(t.dev, &pi, nullptr, &commands));
    auto ca = init<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    ca.commandPool = commands;
    ca.commandBufferCount = 1;
    VkCommandBuffer cmd{};
    VK(CALL(vkAllocateCommandBuffers)(t.dev, &ca, &cmd));
    auto begin = init<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    VK(CALL(vkBeginCommandBuffer)(cmd, &begin));
    CALL(vkCmdBindPipeline)(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    CALL(vkCmdBindDescriptorSets)(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout,
                                  0, 1, &descriptors, 0, nullptr);
    const int params[] = {static_cast<int>(slot), 0};
    CALL(vkCmdPushConstants)(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(params), params);
    CALL(vkCmdDispatch)(cmd, 1, 1, 1);
    VK(CALL(vkEndCommandBuffer)(cmd));
    VkQueue queue{};
    CALL(vkGetDeviceQueue)(t.dev, 0, 0, &queue);
    auto submit = init<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    auto submit_once = [&]() {
        VK(CALL(vkQueueSubmit)(queue, 1, &submit, VK_NULL_HANDLE));
        VK(CALL(vkQueueWaitIdle)(queue));
    };
    submit_once();
    if (late) {
        VkDescriptorUpdateTemplateEntry entry{};
        entry.dstArrayElement = w.dstArrayElement;
        entry.descriptorType = type;
        entry.descriptorCount = w.descriptorCount;
        entry.stride = texel ? sizeof(VkBufferView) : sizeof(VkDescriptorBufferInfo);
        auto ti = init<VkDescriptorUpdateTemplateCreateInfo>(
            VK_STRUCTURE_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_CREATE_INFO);
        ti.templateType = VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET;
        ti.descriptorSetLayout = set;
        ti.descriptorUpdateEntryCount = 1;
        ti.pDescriptorUpdateEntries = &entry;
        VkDescriptorUpdateTemplate tpl{};
        VK(CALL(vkCreateDescriptorUpdateTemplate)(t.dev, &ti, nullptr, &tpl));
        b.fill(info[1]);
        if (texel) v.fill(views[1]);
        const void *data = texel ? static_cast<const void *>(v.data()) : b.data();
        CALL(vkUpdateDescriptorSetWithTemplate)(t.dev, descriptors, tpl, data);
        CALL(vkDestroyDescriptorUpdateTemplate)(t.dev, tpl, nullptr);
        submit_once();
    }
    CALL(vkDestroyCommandPool)(t.dev, commands, nullptr);
    CALL(vkDestroyDescriptorPool)(t.dev, pool, nullptr);
    if (texel)
        for (auto view : views) CALL(vkDestroyBufferView)(t.dev, view, nullptr);
    for (unsigned i = 0; i < 3; ++i) {
        CALL(vkDestroyBuffer)(t.dev, buffers[i], nullptr);
        CALL(vkFreeMemory)(t.dev, memory[i], nullptr);
    }
    t.vkDestroyPipeline(t.dev, pipeline, nullptr);
    CALL(vkDestroyShaderModule)(t.dev, p.stage.module, nullptr);
    CALL(vkDestroyPipelineLayout)(t.dev, layout, nullptr);
    CALL(vkDestroyDescriptorSetLayout)(t.dev, set, nullptr);
    puts("BUFFER_END");
}
} // namespace

int main(int argc, char **argv) {
    require(argc == 3, "client ICD SPV_DIR");
    vkt t{};
    t.spv_dir = argv[2];
    open_device(t, argv[1], true, true);
    for (unsigned kind = 0; kind < 4; ++kind)
        for (unsigned slot : {0u, 2u})
            for (unsigned flags : {0u, 1u, 4u, 5u})
                run(t, kind, slot, flags);
    t.vkDestroyDevice(t.dev, nullptr);
    CALL(vkDestroyInstance)(t.inst, nullptr);
    puts("BUFFER_END pipelines=32 submissions=48");
}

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
    require(features.features.shaderStorageImageArrayDynamicIndexing && di.runtimeDescriptorArray &&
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

template<size_t N>
std::string compile_pipeline(const vkt &t, const std::string &name,
                             VkDescriptorSetLayoutBinding (&bindings)[N],
                             VkDescriptorBindingFlags (&flags)[N]) {
    const auto stage = VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorBindingFlags combined = 0;
    for (auto flag : flags) combined |= flag;
    auto bf = init<VkDescriptorSetLayoutBindingFlagsCreateInfo>(
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO);
    bf.bindingCount = N;
    bf.pBindingFlags = flags;
    auto ds = init<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    ds.bindingCount = N;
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
    auto qpu = assembly(t, pipeline);
    t.vkDestroyPipeline(t.dev, pipeline, nullptr);
    load<PFN_vkDestroyShaderModule>(t, "vkDestroyShaderModule")(t.dev, p.stage.module, nullptr);
    load<PFN_vkDestroyPipelineLayout>(t, "vkDestroyPipelineLayout")(t.dev, layout, nullptr);
    load<PFN_vkDestroyDescriptorSetLayout>(t, "vkDestroyDescriptorSetLayout")(t.dev, set, nullptr);
    return qpu;
}
std::string compile(const vkt &t, bool texel, bool read, bool sized, bool uab, bool partial = false, bool sampled = false) {
    const auto name = (sampled ? "sample" : "") + std::to_string(texel) + std::to_string(read) + std::to_string(sized);
    const auto stage = VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutBinding bindings[] = {
        {0, sampled ? (texel ? VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER :
                                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER)
                    : (texel ? VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER :
                                VK_DESCRIPTOR_TYPE_STORAGE_IMAGE), 3, stage, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, stage, nullptr}
    };
    VkDescriptorBindingFlags flags[] = {VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT, 0};
    if (!uab) flags[0] = 0;
    if (partial) flags[0] |= VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
    return compile_pipeline(t, name, bindings, flags);
}

void split_programs(const vkt &t, bool after, bool change_image) {
    constexpr auto stage = VK_SHADER_STAGE_COMPUTE_BIT;
    constexpr VkDescriptorBindingFlags update = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
    constexpr VkDescriptorBindingFlags partial = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
    constexpr VkDescriptorBindingFlags cases[] = {0, update, partial, partial | update};
    VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 3, stage, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, stage, nullptr},
        {2, VK_DESCRIPTOR_TYPE_SAMPLER, 3, stage, nullptr}
    };
    puts("SPLIT_BEGIN");
    for (int image : {0, 2}) for (int filter : {0, 2}) {
        const auto name = "split" + std::to_string(image) + std::to_string(filter);
        std::array<std::string, 16> code;
        for (unsigned a = 0; a < 4; ++a) for (unsigned b = 0; b < 4; ++b) {
            VkDescriptorBindingFlags flags[] = {cases[a], 0, cases[b]};
            auto &program = code[a * 4 + b];
            program = compile_pipeline(t, name, bindings, flags);
            fwrite(program.data(), 1, program.size(), stderr);
            fputs("---\n", stderr);
        }
        // Use the same binding's update-after-bind mode as the dynamic
        // lookup reference. Leave the other binding independent.
        auto dynamic = [after](unsigned mode) { return after ? unsigned(mode != 0) : mode & 1u; };
        for (unsigned a = 0; a < 4; ++a) for (unsigned b = 0; b < 4; ++b)
            require(code[a * 4 + b] == code[(change_image ? dynamic(a) : (a & 1u)) * 4 + dynamic(b)],
                    "split binding selection");
    }
    puts("SPLIT_PASS pipelines=64 submissions=0");
}
} // namespace

int main(int argc, char **argv) {
    const bool experimental = argc == 4 && !strcmp(argv[3], "split-experimental");
    const bool split = experimental || (argc == 4 && (!strcmp(argv[3], "split-before") ||
                                     !strcmp(argv[3], "split-after")));
    const bool sampled = argc == 4 && (!strcmp(argv[3], "sample-before") ||
                                       !strcmp(argv[3], "sample-after"));
    const bool partial = split || sampled || (argc == 4 && (!strcmp(argv[3], "partial-before") ||
                                      !strcmp(argv[3], "partial-after")));
    require(argc == 4 && (partial || !strcmp(argv[3], "control") || !strcmp(argv[3], "fixed")),
            "runtime ICD SPV_DIR control|fixed|partial-before|partial-after|sample-before|sample-after|split-before|split-after|split-experimental");
    const bool fixed = !strcmp(argv[3], "fixed");
    vkt t{};
    t.spv_dir = argv[2];
    open_device(t, argv[1], partial, sampled || split);
    unsigned errors = 0;
    if (split) {
        split_programs(t, experimental || !strcmp(argv[3], "split-after"), experimental);
    } else if (partial) {
        puts("PARTIAL_BEGIN");
        const bool after = !strcmp(argv[3], sampled ? "sample-after" : "partial-after");
        for (int texel : {0, 1}) for (int read : {0, 1}) for (int sized : {0, 1}) {
            const auto ordinary = compile(t, texel, read, sized, false, false, sampled);
            const auto uab = compile(t, texel, read, sized, true, false, sampled);
            const auto holes = compile(t, texel, read, sized, false, true, sampled);
            const auto both = compile(t, texel, read, sized, true, true, sampled);
            require(ordinary != uab, "controls indistinguishable");
            require(both == uab, "combined flags differ");
            require(holes == (after ? uab : ordinary), "unexpected partial code");
            for (const auto *code : {&ordinary, &uab, &holes, &both}) {
                fwrite(code->data(), 1, code->size(), stderr);
                fputs("---\n", stderr);
            }
        }
        printf("PARTIAL_PASS mode=%s pipelines=32 comparisons=8 submissions=0\n", argv[3]);
    } else for (int uab : {0, 1}) for (int texel : {0, 1}) for (int read : {0, 1}) {
        auto runtime = compile(t, texel, read, false, uab);
        auto sized = compile(t, texel, read, true, uab);
        const bool equal = runtime == sized;
        printf("uab=%d texel=%d read=%d runtime_bytes=%zu sized_bytes=%zu identical=%d\n",
               uab, texel, read, runtime.size(), sized.size(), int(equal));
        for (const auto &code : {runtime, sized}) {
            for (char c : code) fputc(c, stderr);
            fputs("---\n", stderr);
        }
        errors += uab ? (runtime.size() < 10 || sized.size() < 10) :
            (equal != fixed || (!fixed && runtime.size() >= sized.size()));
    }
    t.vkDestroyDevice(t.dev, nullptr);
    load<PFN_vkDestroyInstance>(t, "vkDestroyInstance")(t.inst, nullptr);
    require(!errors, "unexpected sized vs unsized assembly");
    puts("OFFLINE_COMPILE_OK");
}

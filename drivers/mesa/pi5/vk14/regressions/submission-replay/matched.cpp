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
void open_device(vkt &t, const char *icd) {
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
    LOAD(vkCreateGraphicsPipelines);
    LOAD(vkDestroyPipeline);
    LOAD(vkCreatePipelineBinariesKHR);
    LOAD(vkDestroyPipelineBinaryKHR);
    LOAD(vkGetPipelineBinaryDataKHR);
    LOAD(vkReleaseCapturedPipelineDataKHR);
    uint32_t count = 1;
    VK(t.vkEnumeratePhysicalDevices(t.inst, &count, &t.pd));
    require(count == 1, "expected one shim device");
    t.vkGetPhysicalDeviceProperties(t.pd, &t.props);
    require(strncmp(t.props.deviceName, "V3D", 3) == 0 && t.props.apiVersion >= VK_API_VERSION_1_4,
            "expected V3D Vulkan 1.4");
    auto binary = init<VkPhysicalDevicePipelineBinaryFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_BINARY_FEATURES_KHR);
    auto rendering = init<VkPhysicalDeviceDynamicRenderingFeatures>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES);
    rendering.pNext = &binary;
    auto features = init<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
    features.pNext = &rendering;
    t.vkGetPhysicalDeviceFeatures2(t.pd, &features);
    require(features.features.tessellationShader && features.features.shaderCullDistance &&
            t.props.limits.maxTessellationPatchSize >= 32 && rendering.dynamicRendering &&
            binary.pipelineBinaries, "missing tessellation, cull distance, dynamic rendering or binaries");
    features.features = {};
    features.features.tessellationShader = VK_TRUE;
    features.features.shaderCullDistance = VK_TRUE;
    float priority = 1;
    auto queue = init<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    const char *ext = "VK_KHR_pipeline_binary";
    auto info = init<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
    info.pNext = &features;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queue;
    info.enabledExtensionCount = 1;
    info.ppEnabledExtensionNames = &ext;
    VK(t.vkCreateDevice(t.pd, &info, nullptr, &t.dev));
    fprintf(stderr, "PROBE_DEVICE name=%s api=%u.%u.%u\n", t.props.deviceName,
            VK_API_VERSION_MAJOR(t.props.apiVersion), VK_API_VERSION_MINOR(t.props.apiVersion),
            VK_API_VERSION_PATCH(t.props.apiVersion));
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

VkPipelineBinaryKHR make_binary(const vkt &t, VkPipeline pipeline,
                                const VkPipelineBinaryKeysAndDataKHR *serialized = nullptr) {
    auto ci = init<VkPipelineBinaryCreateInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_BINARY_CREATE_INFO_KHR);
    ci.pipeline = pipeline;
    ci.pKeysAndDataInfo = serialized;
    auto out = init<VkPipelineBinaryHandlesInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_BINARY_HANDLES_INFO_KHR);
    VK(t.vkCreatePipelineBinariesKHR(t.dev, &ci, nullptr, &out));
    require(out.pipelineBinaryCount == 1, "expected one V3DV binary");
    VkPipelineBinaryKHR handle{};
    out.pPipelineBinaries = &handle;
    VK(t.vkCreatePipelineBinariesKHR(t.dev, &ci, nullptr, &out));
    require(out.pipelineBinaryCount == 1 && handle, "invalid V3DV binary");
    return handle;
}

struct Blob {
    VkPipelineBinaryKeyKHR key = init<VkPipelineBinaryKeyKHR>(VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR);
    std::vector<unsigned char> bytes;
    Blob(const vkt &t, VkPipelineBinaryKHR handle) {
        auto info = init<VkPipelineBinaryDataInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_BINARY_DATA_INFO_KHR);
        info.pipelineBinary = handle;
        size_t n = 0;
        VK(t.vkGetPipelineBinaryDataKHR(t.dev, &info, &key, &n, nullptr));
        require(n && n <= 64 * 1024 * 1024 && key.keySize && key.keySize <= sizeof(key.key),
                "invalid V3DV binary size");
        const auto query = key;
        bytes.resize(n);
        VK(t.vkGetPipelineBinaryDataKHR(t.dev, &info, &key, &n, bytes.data()));
        require(n == bytes.size() && key.keySize == query.keySize &&
                !memcmp(key.key, query.key, key.keySize), "binary size or key changed");
    }
    VkPipelineBinaryKHR restore(const vkt &t) {
        VkPipelineBinaryDataKHR data{};
        data.dataSize = bytes.size();
        data.pData = bytes.data();
        VkPipelineBinaryKeysAndDataKHR input{};
        input.binaryCount = 1;
        input.pPipelineBinaryKeys = &key;
        input.pPipelineBinaryData = &data;
#ifdef TEST_IMPORT_CLEANUP
        require(!getenv("COMMAND_TEST_BINARY_FAULT"), "unexpected fault environment");
        for (auto fault : {"alloc", "map", "after_map"}) {
            auto ci = init<VkPipelineBinaryCreateInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_BINARY_CREATE_INFO_KHR);
            ci.pKeysAndDataInfo = &input;
            VkPipelineBinaryKHR output{};
            auto out = init<VkPipelineBinaryHandlesInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_BINARY_HANDLES_INFO_KHR);
            out.pipelineBinaryCount = 1;
            out.pPipelineBinaries = &output;
            require(!setenv("COMMAND_TEST_BINARY_FAULT", fault, 1), "arm failure");
            VkResult result = t.vkCreatePipelineBinariesKHR(t.dev, &ci, nullptr, &out);
            require(!unsetenv("COMMAND_TEST_BINARY_FAULT"), "disarm failure");
            require(result == VK_ERROR_OUT_OF_HOST_MEMORY && !output, "failed import exposed a binary");
        }
#endif
        return make_binary(t, VK_NULL_HANDLE, &input);
    }
};

#include "scene.inc"
void test(const vkt &t, VkPipelineLayout layout, const std::array<VkShaderModule,4> &modules,
          unsigned id, uint32_t points, bool explicit_origin, VkTessellationDomainOrigin origin) {
    auto vi = init<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    auto ia = init<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    ia.topology = points ? VK_PRIMITIVE_TOPOLOGY_PATCH_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    auto domain = init<VkPipelineTessellationDomainOriginStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_DOMAIN_ORIGIN_STATE_CREATE_INFO);
    domain.domainOrigin = origin;
    auto ts = init<VkPipelineTessellationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO);
    ts.patchControlPoints = points;
    ts.pNext = explicit_origin ? &domain : nullptr;
    VkViewport vp{0,0,32,32,0,1};
    VkRect2D sc{{0,0},{32,32}};
    auto view = init<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
    view.viewportCount = view.scissorCount = 1;
    view.pViewports = &vp;
    view.pScissors = &sc;
    auto rs = init<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    rs.lineWidth = 1;
    auto ms = init<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState color{};
    color.colorWriteMask = 15;
    auto blend = init<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    blend.attachmentCount = 1;
    blend.pAttachments = &color;
    Scene scene(t);
    VkVertexInputBindingDescription binding{0,32,VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[] = {
        {0,0,VK_FORMAT_R32G32B32A32_SFLOAT,0},
        {1,0,VK_FORMAT_R32G32B32A32_SFLOAT,16},
    };
    vi.vertexBindingDescriptionCount=1;
    vi.pVertexBindingDescriptions=&binding;
    vi.vertexAttributeDescriptionCount=2;
    vi.pVertexAttributeDescriptions=attrs;
    auto ds = init<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    ds.depthTestEnable=ds.depthWriteEnable=VK_TRUE;
    ds.depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL;
    ds.maxDepthBounds=1.0f;
    auto capture = init<VkPipelineCreateFlags2CreateInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR);
    capture.flags = VK_PIPELINE_CREATE_2_CAPTURE_DATA_BIT_KHR;
    auto ci = init<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    ci.pNext = &capture;
    ci.renderPass = scene.pass[0];
    ci.pDepthStencilState = &ds;
    ci.layout = layout;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pTessellationState = points ? &ts : nullptr;
    ci.pViewportState = &view;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pColorBlendState = &blend;
    constexpr VkShaderStageFlagBits bits[] = {VK_SHADER_STAGE_VERTEX_BIT,
        VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
        VK_SHADER_STAGE_FRAGMENT_BIT};
    VkPipelineShaderStageCreateInfo stages[4]{};
    ci.pStages = stages;
    for (unsigned i = 0; i < modules.size(); ++i) {
        if (!points && (i == 1 || i == 2)) continue;
        auto &s = stages[ci.stageCount++];
        s.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        s.stage = bits[i];
        s.module = modules[i];
        s.pName = "main";
    }
    auto create = [&](const char *route) {
        fprintf(stderr, "PROBE id=%u route=%s tess=%u points=%u origin=%u explicit=%u\n",
                id, route, unsigned(points != 0), points, unsigned(origin), unsigned(explicit_origin));
        VkPipeline pipeline{};
        VK(t.vkCreateGraphicsPipelines(t.dev, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline));
        require(pipeline, "null graphics pipeline");
        return pipeline;
    };
    auto original = create("capture");
    auto direct = make_binary(t, original);
    auto release = init<VkReleaseCapturedPipelineDataInfoKHR>(VK_STRUCTURE_TYPE_RELEASE_CAPTURED_PIPELINE_DATA_INFO_KHR);
    release.pipeline = original;
    VK(t.vkReleaseCapturedPipelineDataKHR(t.dev, &release, nullptr));
    auto bi = init<VkPipelineBinaryInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_BINARY_INFO_KHR);
    capture.pNext = &bi;
    bi.binaryCount = 1;
    bi.pPipelineBinaries = &direct;
    for (unsigned i=0;i<ci.stageCount;++i) stages[i].module=VK_NULL_HANDLE;
    auto replay = create("direct");
    scene.record(original,replay);
    t.vkDestroyPipeline(t.dev,replay,nullptr);
    t.vkDestroyPipelineBinaryKHR(t.dev,direct,nullptr);
    t.vkDestroyPipeline(t.dev,original,nullptr);
}
} // namespace
int main(int argc, char **argv) {
    require(argc == 3, "usage: probe ICD SPV_DIR");
    vkt t{};
    t.spv_dir = argv[2];
    open_device(t, argv[1]);
    auto info = init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    VkPipelineLayout layout{};
    VK(t.vkCreatePipelineLayout(t.dev, &info, nullptr, &layout));
    const std::array<VkShaderModule,4> modules{shader(t, "match.vert"), shader(t, "match.tesc"),
                                               shader(t, "match.tese"), shader(t, "match.frag")};
    test(t, layout, modules, 1, 3, false, VK_TESSELLATION_DOMAIN_ORIGIN_UPPER_LEFT);
    auto destroy_shader = load<PFN_vkDestroyShaderModule>(t, "vkDestroyShaderModule");
    for (auto module : modules) destroy_shader(t.dev, module, nullptr);
    load<PFN_vkDestroyPipelineLayout>(t, "vkDestroyPipelineLayout")(t.dev, layout, nullptr);
    t.vkDestroyDevice(t.dev, nullptr);
    load<PFN_vkDestroyInstance>(t, "vkDestroyInstance")(t.inst, nullptr);
    dlclose(t.lib);
    puts("SCENE_OK cases=1 pipelines=2 submissions=0 driver_state=external_trace_required");
}

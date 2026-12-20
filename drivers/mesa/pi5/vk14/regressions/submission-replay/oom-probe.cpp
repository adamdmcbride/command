// Offline V3DV graphics pipeline binary probe. No command buffers or submissions.
// Reuse the public types and ICD dispatch table from vk14/tools/vkt.h. Its
// implementation is C-only, so generate the declaration prefix in scratch:
// sed '/^static int vkt_fail/,$d' "$tools/vkt.h" > vkt-api.h
// echo '#endif' >> vkt-api.h
// g++ -std=c++17 -O1 -g -Wall -I. -I"$inc" oom-probe.cpp -ldl -o oom-probe
// Uses tl.vert, tl.tesc, tlc.tese, tlc.frag as <name>.spv, as in vk14.sh.
// LD_PRELOAD=/path/libv3d_noop_drm_shim.so MESA_SHADER_CACHE_DISABLE=true ./oom-probe ICD SPV_DIR control|fixed [compute]
// Require SPILL_SCAN and SPILL_DECLINED from the private diagnostic build.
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

bool fixed;
unsigned attempts;

template<typename Create>
VkPipeline exercise(const vkt &t, unsigned id, const char *route, Create create) {
    require(!getenv("COMMAND_TEST_SPILL"), "spill hook already armed");
    VkPipeline failed{};
    require(!setenv("COMMAND_TEST_SPILL", "fail", 1), "arm spill hook");
    VkResult result = create(&failed);
    require(!unsetenv("COMMAND_TEST_SPILL"), "disarm spill hook");
    fprintf(stderr, "SPILL_RESULT id=%u route=%s result=%d handle=%d\n",
            id, route, int(result), int(failed != VK_NULL_HANDLE));
    if (fixed)
        require(result == VK_ERROR_OUT_OF_DEVICE_MEMORY && !failed,
                "failed spill produced a pipeline or wrong status");
    else
        require(result == VK_SUCCESS && failed, "control did not reproduce lost error");
    if (failed)
        t.vkDestroyPipeline(t.dev, failed, nullptr);
    VkPipeline pipeline{};
    VK(create(&pipeline));
    require(pipeline, "null retry pipeline");
    ++attempts;
    printf("SPILL_RETRY id=%u route=%s ok=1\n", id, route);
    return pipeline;
}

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
    VkViewport vp{0,0,16,16,0,1};
    VkRect2D sc{{0,0},{16,16}};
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
    VkFormat fmt = VK_FORMAT_R32G32B32A32_UINT;
    auto rendering = init<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &fmt;
    auto capture = init<VkPipelineCreateFlags2CreateInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR);
    capture.flags = VK_PIPELINE_CREATE_2_CAPTURE_DATA_BIT_KHR;
    rendering.pNext = &capture;
    auto ci = init<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    ci.pNext = &rendering;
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
        return exercise(t, id, route, [&](VkPipeline *out) {
            return t.vkCreateGraphicsPipelines(t.dev, VK_NULL_HANDLE, 1, &ci, nullptr, out);
        });
    };
    auto original = create("capture");
    auto direct = make_binary(t, original);
    auto release = init<VkReleaseCapturedPipelineDataInfoKHR>(VK_STRUCTURE_TYPE_RELEASE_CAPTURED_PIPELINE_DATA_INFO_KHR);
    release.pipeline = original;
    VK(t.vkReleaseCapturedPipelineDataKHR(t.dev, &release, nullptr));
    t.vkDestroyPipeline(t.dev, original, nullptr);
    Blob blob(t, direct);
    auto bi = init<VkPipelineBinaryInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_BINARY_INFO_KHR);
    rendering.pNext = &bi;
    bi.binaryCount = 1;
    for (unsigned i = 0; i < ci.stageCount; ++i) stages[i].module = VK_NULL_HANDLE;
    auto replay = [&](VkPipelineBinaryKHR handle, const char *route) {
        bi.pPipelineBinaries = &handle;
        auto pipeline = create(route);
        t.vkDestroyPipelineBinaryKHR(t.dev, handle, nullptr);
        t.vkDestroyPipeline(t.dev, pipeline, nullptr);
        bi.pPipelineBinaries = nullptr;
    };
    replay(direct, "direct");
    auto imported = blob.restore(t);
    Blob second(t, imported);
    require(second.bytes.size() == blob.bytes.size(), "imported binary size differs");
    require(second.key.keySize == blob.key.keySize &&
            !memcmp(second.key.key, blob.key.key, blob.key.keySize), "imported binary key differs");
    replay(imported, "import");
    printf("ROUNDTRIP id=%u stages=%u points=%u origin=%u bytes=%zu key_bytes=%u\n",
           id, ci.stageCount, points, unsigned(origin), blob.bytes.size(), blob.key.keySize);
}
void compute(const vkt &t, VkPipelineLayout layout) {
    auto make = load<PFN_vkCreateComputePipelines>(t, "vkCreateComputePipelines");
    auto module = shader(t, "spill.comp");
    auto capture = init<VkPipelineCreateFlags2CreateInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR);
    capture.flags = VK_PIPELINE_CREATE_2_CAPTURE_DATA_BIT_KHR;
    auto ci = init<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
    ci.pNext = &capture;
    ci.layout = layout;
    ci.stage = init<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = module;
    ci.stage.pName = "main";
    auto create = [&](const char *route) {
        return exercise(t, 4, route, [&](VkPipeline *out) {
            return make(t.dev, VK_NULL_HANDLE, 1, &ci, nullptr, out);
        });
    };
    auto original = create("capture");
    auto direct = make_binary(t, original);
    auto release = init<VkReleaseCapturedPipelineDataInfoKHR>(VK_STRUCTURE_TYPE_RELEASE_CAPTURED_PIPELINE_DATA_INFO_KHR);
    release.pipeline = original;
    VK(t.vkReleaseCapturedPipelineDataKHR(t.dev, &release, nullptr));
    t.vkDestroyPipeline(t.dev, original, nullptr);
    load<PFN_vkDestroyShaderModule>(t, "vkDestroyShaderModule")(t.dev, module, nullptr);
    Blob blob(t, direct);
    auto bi = init<VkPipelineBinaryInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_BINARY_INFO_KHR);
    ci.pNext = &bi;
    ci.stage.module = VK_NULL_HANDLE;
    bi.binaryCount = 1;
    auto replay = [&](VkPipelineBinaryKHR handle, const char *route) {
        bi.pPipelineBinaries = &handle;
        auto pipeline = create(route);
        t.vkDestroyPipelineBinaryKHR(t.dev, handle, nullptr);
        t.vkDestroyPipeline(t.dev, pipeline, nullptr);
    };
    replay(direct, "direct");
    replay(blob.restore(t), "import");
}
} // namespace

int main(int argc, char **argv) {
    require((argc == 4 || (argc == 5 && !strcmp(argv[4], "compute"))) &&
            (!strcmp(argv[3], "control") || !strcmp(argv[3], "fixed")),
            "usage: oom-probe ICD SPV_DIR control|fixed [compute]");
    fixed = !strcmp(argv[3], "fixed");
    vkt t{};
    t.spv_dir = argv[2];
    open_device(t, argv[1]);
    auto info = init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    VkPipelineLayout layout{};
    VK(t.vkCreatePipelineLayout(t.dev, &info, nullptr, &layout));
    const std::array<VkShaderModule,4> modules{shader(t, "tl.vert"), shader(t, "tl.tesc"),
                                               shader(t, "tlc.tese"), shader(t, "tlc.frag")};
    test(t, layout, modules, 0, 0, false, VK_TESSELLATION_DOMAIN_ORIGIN_UPPER_LEFT);
    test(t, layout, modules, 1, 3, false, VK_TESSELLATION_DOMAIN_ORIGIN_UPPER_LEFT);
    test(t, layout, modules, 2, 4, true, VK_TESSELLATION_DOMAIN_ORIGIN_LOWER_LEFT);
    test(t, layout, modules, 3, 32, true, VK_TESSELLATION_DOMAIN_ORIGIN_UPPER_LEFT);
    if (argc == 5)
        compute(t, layout);
    auto destroy_shader = load<PFN_vkDestroyShaderModule>(t, "vkDestroyShaderModule");
    for (auto module : modules) destroy_shader(t.dev, module, nullptr);
    load<PFN_vkDestroyPipelineLayout>(t, "vkDestroyPipelineLayout")(t.dev, layout, nullptr);
    t.vkDestroyDevice(t.dev, nullptr);
    load<PFN_vkDestroyInstance>(t, "vkDestroyInstance")(t.inst, nullptr);
    dlclose(t.lib);
    require(attempts == (argc == 5 ? 15u : 12u), "unexpected test count");
    printf("SPILL_PROBE_OK mode=%s attempts=%u retries=%u submissions=0\n",
           argv[3], attempts, attempts);
}

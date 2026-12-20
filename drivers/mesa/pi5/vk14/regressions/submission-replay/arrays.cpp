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
    require(di.descriptorBindingVariableDescriptorCount && di.descriptorBindingUniformBufferUpdateAfterBind &&
            di.descriptorBindingStorageBufferUpdateAfterBind && di.shaderUniformTexelBufferArrayDynamicIndexing &&
            features.features.shaderUniformBufferArrayDynamicIndexing && features.features.shaderStorageBufferArrayDynamicIndexing, "buffer features");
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

// Public Vulkan commands. The no-device collector observes only the kernel
// submission lists. Neither shader output nor rendering is simulated.
#define CALL(fn) load<PFN_##fn>(t, #fn)
struct Buffer {
    VkBuffer buf{};
    VkDeviceMemory mem{};
    VkBufferView view{};
    void create(const vkt &t, VkBufferUsageFlags usage, bool texel=false) {
        auto b = init<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        b.size=256; b.usage=usage;
        VK(CALL(vkCreateBuffer)(t.dev,&b,nullptr,&buf));
        VkMemoryRequirements req{};
        CALL(vkGetBufferMemoryRequirements)(t.dev,buf,&req);
        VkPhysicalDeviceMemoryProperties types{};
        CALL(vkGetPhysicalDeviceMemoryProperties)(t.pd,&types);
        auto m=init<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        m.allocationSize=req.size;
        constexpr auto flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        while(m.memoryTypeIndex<types.memoryTypeCount &&
             (!(req.memoryTypeBits & (1u<<m.memoryTypeIndex)) ||
              (types.memoryTypes[m.memoryTypeIndex].propertyFlags&flags)!=flags)) ++m.memoryTypeIndex;
        require(m.memoryTypeIndex<types.memoryTypeCount,"host coherent");
        VK(CALL(vkAllocateMemory)(t.dev,&m,nullptr,&mem));
        VK(CALL(vkBindBufferMemory)(t.dev,buf,mem,0));
        void *ptr{};
        VK(CALL(vkMapMemory)(t.dev,mem,0,VK_WHOLE_SIZE,0,&ptr));
        memset(ptr,0,256);
        const VkDispatchIndirectCommand dimensions{1,1,1};
        memcpy(ptr,&dimensions,sizeof dimensions);
        CALL(vkUnmapMemory)(t.dev,mem);
        if (texel) {
            auto v=init<VkBufferViewCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO);
            v.buffer=buf; v.format=VK_FORMAT_R32_SINT;v.range=256;
            VK(CALL(vkCreateBufferView)(t.dev,&v,nullptr,&view));
        }
    }
    void destroy(const vkt &t) {
        if(view) CALL(vkDestroyBufferView)(t.dev,view,nullptr);
        CALL(vkDestroyBuffer)(t.dev,buf,nullptr);
        CALL(vkFreeMemory)(t.dev,mem,nullptr);
        *this={};
    }
};
void exercise(const vkt &t, unsigned kind, unsigned mask, unsigned length) {
    const bool uab=mask&1, partial=mask&2, variable=length!=0, texel=kind<3;
    const unsigned size=variable ? length:3, slot=variable ? size-1:1;
    printf("CASE %u %u %u\n",kind,mask,length);
    const VkDescriptorType type[]={VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER,VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER,
        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};
    const VkBufferUsageFlags usage[]={VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT,
        VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT,VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT,
        VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
    Buffer src[4], out, count;
    for(auto &s:src) s.create(t,usage[kind],texel);
    out.create(t,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    count.create(t,VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
    constexpr auto stage=VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutBinding bindings[]={{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,stage,nullptr},
                                           {1,type[kind],3,stage,nullptr}};
    VkDescriptorBindingFlags flags[2]{};
    if (uab) flags[1]|=VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
    if (partial) flags[1]|=VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
    if (variable) flags[1]|=VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT;
    auto bf=init<VkDescriptorSetLayoutBindingFlagsCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO);
    bf.bindingCount=2;bf.pBindingFlags=flags;
    auto ds=init<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    ds.bindingCount=2;ds.pBindings=bindings;ds.pNext=&bf;
    if(uab) ds.flags=VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    VkDescriptorSetLayout set{};
    VK(t.vkCreateDescriptorSetLayout(t.dev,&ds,nullptr,&set));
    const VkPushConstantRange push{stage,0,8};
    auto l=init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    l.setLayoutCount=l.pushConstantRangeCount=1;
    l.pSetLayouts=&set;l.pPushConstantRanges=&push;
    VkPipelineLayout layout{};
    VK(t.vkCreatePipelineLayout(t.dev,&l,nullptr,&layout));
    auto p=init<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
    p.layout=layout;p.flags=VK_PIPELINE_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_KHR;
    p.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    p.stage.stage=stage;p.stage.pName="main";
    p.stage.module=shader(t,(std::to_string(kind)+std::to_string(variable)).c_str());
    VkPipeline pipeline{};
    VK(t.vkCreateComputePipelines(t.dev,VK_NULL_HANDLE,1,&p,nullptr,&pipeline));
    auto code=assembly(t,pipeline);
    fprintf(stderr,"%u %u %u\n%s\n",kind,mask,length,code.c_str());
    auto pi=init<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2},{type[kind],6}};
    pi.poolSizeCount=2;pi.maxSets=2;pi.pPoolSizes=sizes;
    if(uab) pi.flags=VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    VkDescriptorPool pool{};
    VK(CALL(vkCreateDescriptorPool)(t.dev,&pi,nullptr,&pool));
    VkDescriptorSetLayout layouts[]={set,set};
    VkDescriptorSet sets[2]{};
    uint32_t lengths[]={size,size};
    auto var=init<VkDescriptorSetVariableDescriptorCountAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO);
    var.descriptorSetCount=2;var.pDescriptorCounts=lengths;
    auto ai=init<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    if (variable) ai.pNext=&var;
    ai.descriptorPool=pool;ai.descriptorSetCount=2;ai.pSetLayouts=layouts;
    VK(CALL(vkAllocateDescriptorSets)(t.dev,&ai,sets));
    auto write=[&](VkDescriptorSet dest, unsigned index,const Buffer &resource,bool input=true){
        auto w=init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        w.dstSet=dest;w.dstBinding=input;w.dstArrayElement=index;w.descriptorCount=1;
        VkDescriptorBufferInfo info{resource.buf,0,256};
        w.descriptorType=bindings[input].descriptorType;
        if (input && texel) w.pTexelBufferView=&resource.view;
        else w.pBufferInfo=&info;
        CALL(vkUpdateDescriptorSets)(t.dev,1,&w,0,nullptr);
    };
    write(sets[0],0,out,false);
    auto update=[&](unsigned current){
        for(unsigned i=0;i<size;++i) {
            if (partial && i!=slot) continue;
            if(current!=2) write(sets[0],i,src[current]);
            else {
                write(sets[1],i,src[current]);
                auto copy=init<VkCopyDescriptorSet>(VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET);
                copy.srcSet=sets[1];copy.dstSet=sets[0];copy.srcBinding=copy.dstBinding=1;
                copy.srcArrayElement=copy.dstArrayElement=i;copy.descriptorCount=1;
                CALL(vkUpdateDescriptorSets)(t.dev,0,nullptr,1,&copy);
            }
        }
    };
    update(0);
    // Only the chosen element is accessed. One different slot is left unwritten
    // for 3-element partial bindings, another references retired memory.
    if(partial && size>1) write(sets[0],(slot+1)%size,src[3]);
    src[3].destroy(t);
    Buffer spare;spare.create(t,usage[kind],texel);
    auto co=init<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    VkCommandPool commands{};
    VK(CALL(vkCreateCommandPool)(t.dev,&co,nullptr,&commands));
    auto ca=init<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    ca.commandPool=commands;ca.commandBufferCount=2;
    VkCommandBuffer cmds[2]{};
    VK(CALL(vkAllocateCommandBuffers)(t.dev,&ca,cmds));
    for(unsigned i=0;i<2;++i){
        auto cmd=cmds[i];
        auto begin=init<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        VK(CALL(vkBeginCommandBuffer)(cmd,&begin));
        CALL(vkCmdBindPipeline)(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
        CALL(vkCmdBindDescriptorSets)(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,sets,0,nullptr);
        const uint32_t params[]={slot,123};
        CALL(vkCmdPushConstants)(cmd,layout,stage,0,sizeof params,params);
        if(i) CALL(vkCmdDispatchIndirect)(cmd,count.buf,0);
        else CALL(vkCmdDispatch)(cmd,1,1,1);
        VK(CALL(vkEndCommandBuffer)(cmd));
    }
    VkQueue queue{};
    CALL(vkGetDeviceQueue)(t.dev,0,0,&queue);
    auto submit=init<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    submit.commandBufferCount=1;
    for(unsigned rep=1;rep<=2;++rep){
        if(uab) update(rep);
        for(auto &cmd:cmds){
            submit.pCommandBuffers=&cmd;
            VK(CALL(vkQueueSubmit)(queue,1,&submit,VK_NULL_HANDLE));
            VK(CALL(vkQueueWaitIdle)(queue));
        }
    }
    CALL(vkDestroyCommandPool)(t.dev,commands,nullptr);
    CALL(vkDestroyDescriptorPool)(t.dev,pool,nullptr);
    t.vkDestroyPipeline(t.dev,pipeline,nullptr);
    CALL(vkDestroyShaderModule)(t.dev,p.stage.module,nullptr);
    CALL(vkDestroyPipelineLayout)(t.dev,layout,nullptr);
    CALL(vkDestroyDescriptorSetLayout)(t.dev,set,nullptr);
    spare.destroy(t); count.destroy(t);out.destroy(t);
    for(unsigned i=0;i<3;++i) src[i].destroy(t);
    puts("END");
}
}
int main(int argc,char **argv) {
    setvbuf(stdout,nullptr,_IOLBF,0);
    require(argc==3 && std::ifstream("/dev/dri").fail(),"isolated no-device run");
    vkt t{};t.spv_dir=argv[2];
    open_device(t,argv[1],true,true);
    for(unsigned kind=0;kind<5;++kind) for(unsigned mask=0;mask<4;++mask)
        for(unsigned length=0;length<=3;++length) exercise(t,kind,mask,length);
    t.vkDestroyDevice(t.dev,nullptr);
    CALL(vkDestroyInstance)(t.inst,nullptr);
    puts("MOCK_COMPLETE");
}

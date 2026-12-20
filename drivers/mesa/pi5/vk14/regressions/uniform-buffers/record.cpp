// SPDX-License-Identifier: MIT
// Record only. No Vulkan queue is acquired and no work is submitted.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <string>
#include <unistd.h>
#include <cerrno>
#include <vector>

#define REQUIRE(expr) do { if (!(expr)) { std::fprintf(stderr,"REFUSED line=%d %s\n",__LINE__,#expr); return 2; } } while (0)
#define VK(expr) REQUIRE((expr)==VK_SUCCESS)
#define GET(f) auto f=reinterpret_cast<PFN_##f>(get(instance,#f)); REQUIRE(f)
template<class T> T info(VkStructureType type) { T s{}; s.sType=type; return s; }

int main(int argc, char **argv) {
    REQUIRE(argc==5 && access("/dev/dri",F_OK)==-1 && errno==ENOENT);
    const auto shim=std::getenv("LD_PRELOAD");
    REQUIRE(shim && !std::strpbrk(shim,": \t\n") &&
            std::strstr(shim,"libv3d_noop_drm_shim.so") && dlopen(shim,RTLD_NOW|RTLD_NOLOAD));
    for(auto key:{"VKT_GPU","V3DV_DEBUG","V3D_DEBUG","MESA_VK_VERSION_OVERRIDE"}) REQUIRE(!std::getenv(key));
    const std::string mode=argv[3];
    const bool sampled = mode=="images" || mode=="shared";
    const bool unique = mode=="unique" || mode=="images";
    char *end=nullptr;
    const long parsed=std::strtol(argv[4], &end, 10);
    REQUIRE(*end=='\0' && parsed>0 && parsed<=256 && (sampled || unique || mode=="alias"));
    const int count=static_cast<int>(parsed);
    void *driver=dlopen(argv[1],RTLD_LOCAL|RTLD_NOW);
    REQUIRE(driver);
    auto get=reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(driver,"vk_icdGetInstanceProcAddr"));
    REQUIRE(get);
    VkInstance instance{};
    GET(vkCreateInstance);
    auto app=info<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
    app.apiVersion=VK_API_VERSION_1_4;
    auto ii=info<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
    ii.pApplicationInfo=&app;
    VK(vkCreateInstance(&ii,nullptr,&instance));
    GET(vkEnumeratePhysicalDevices); GET(vkGetPhysicalDeviceProperties); GET(vkGetPhysicalDeviceMemoryProperties);
    GET(vkGetPhysicalDeviceQueueFamilyProperties); GET(vkCreateDevice); GET(vkDestroyInstance);
    uint32_t n=1;
    VkPhysicalDevice pd{};
    VK(vkEnumeratePhysicalDevices(instance,&n,&pd));
    VkPhysicalDeviceProperties prop{};
    vkGetPhysicalDeviceProperties(pd,&prop);
    REQUIRE(n==1 && !std::strncmp(prop.deviceName,"V3D",3) && prop.apiVersion>=VK_API_VERSION_1_4);
    REQUIRE(prop.limits.maxPushConstantsSize>=128);
    VkQueueFamilyProperties queueProp{};
    n=1;
    vkGetPhysicalDeviceQueueFamilyProperties(pd,&n,&queueProp);
    REQUIRE(n && (queueProp.queueFlags&VK_QUEUE_COMPUTE_BIT));
    float priority=1;
    auto q=info<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
    q.queueCount=1; q.pQueuePriorities=&priority;
    auto d=info<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
    d.queueCreateInfoCount=1; d.pQueueCreateInfos=&q;
    VkDevice device{};
    VK(vkCreateDevice(pd,&d,nullptr,&device));
    GET(vkDestroyDevice); GET(vkCreateBuffer); GET(vkDestroyBuffer); GET(vkGetBufferMemoryRequirements);
    GET(vkAllocateMemory); GET(vkFreeMemory); GET(vkBindBufferMemory);
    GET(vkCreateDescriptorPool); GET(vkDestroyDescriptorPool); GET(vkCreateDescriptorSetLayout);
    GET(vkDestroyDescriptorSetLayout); GET(vkAllocateDescriptorSets); GET(vkUpdateDescriptorSets);
    GET(vkCreateShaderModule); GET(vkDestroyShaderModule); GET(vkCreateComputePipelines);
    GET(vkCreatePipelineLayout); GET(vkDestroyPipelineLayout); GET(vkDestroyPipeline);
    GET(vkCreateCommandPool); GET(vkDestroyCommandPool); GET(vkAllocateCommandBuffers);
    GET(vkBeginCommandBuffer); GET(vkEndCommandBuffer); GET(vkResetCommandBuffer);
    GET(vkCmdBindPipeline); GET(vkCmdBindDescriptorSets); GET(vkCmdPushConstants); GET(vkCmdDispatch);
    GET(vkCreateImage); GET(vkCreateImageView); GET(vkCreateSampler);
    GET(vkGetImageMemoryRequirements); GET(vkBindImageMemory);
    GET(vkDestroyImage); GET(vkDestroyImageView); GET(vkDestroySampler);
    constexpr unsigned slots = 16;
    constexpr unsigned textures = 8;
    const unsigned buffers=sampled ? slots-textures : slots;
    std::array<VkImage,textures> images{};
    std::array<VkImageView,textures> views{};
    VkSampler sampler{};
    constexpr auto stage=VK_SHADER_STAGE_COMPUTE_BIT;
    VkPhysicalDeviceMemoryProperties mem{};
    vkGetPhysicalDeviceMemoryProperties(pd,&mem);
    std::array<VkDescriptorSetLayoutBinding,slots> bindings{};
    std::array<VkBuffer,slots> bufs{};
    std::array<VkDeviceMemory,slots> backing{};
    for(unsigned i=0;i<buffers;++i) {
        auto bi=info<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        bi.size=1024;
        bi.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        VK(vkCreateBuffer(device,&bi,nullptr,&bufs[i]));
        VkMemoryRequirements mr{};
        vkGetBufferMemoryRequirements(device,bufs[i],&mr);
        auto ai=info<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        ai.allocationSize=mr.size;
        REQUIRE(mr.memoryTypeBits);
        ai.memoryTypeIndex=__builtin_ctz(mr.memoryTypeBits);
        REQUIRE(ai.memoryTypeIndex<mem.memoryTypeCount);
        VK(vkAllocateMemory(device,&ai,nullptr,&backing[i]));
        VK(vkBindBufferMemory(device,bufs[i],backing[i],0));
        bindings[i]={i, i<8 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,stage,nullptr};
    }
    if (sampled) {
        auto si=info<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
        VK(vkCreateSampler(device,&si,nullptr,&sampler));
        for (unsigned i=0; i<textures; ++i) {
            const unsigned binding=buffers+i;
            bindings[binding]={binding,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,stage,nullptr};
            auto image=info<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
            image.imageType=VK_IMAGE_TYPE_2D;
            image.extent={8,8,1};
            image.arrayLayers=image.mipLevels=1;
            image.format=VK_FORMAT_R8G8B8A8_UNORM;
            image.samples=VK_SAMPLE_COUNT_1_BIT;
            image.usage=VK_IMAGE_USAGE_SAMPLED_BIT;
            VK(vkCreateImage(device,&image,nullptr,&images[i]));
            VkMemoryRequirements mr{};
            vkGetImageMemoryRequirements(device,images[i],&mr);
            REQUIRE(mr.memoryTypeBits);
            auto ai=info<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
            ai.allocationSize=mr.size;
            ai.memoryTypeIndex=__builtin_ctz(mr.memoryTypeBits);
            REQUIRE(ai.memoryTypeIndex<mem.memoryTypeCount);
            VK(vkAllocateMemory(device,&ai,nullptr,&backing[binding]));
            VK(vkBindImageMemory(device,images[i],backing[binding],0));
            auto vi=info<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
            vi.viewType=VK_IMAGE_VIEW_TYPE_2D;
            vi.image=images[i];
            vi.format=image.format;
            vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            VK(vkCreateImageView(device,&vi,nullptr,&views[i]));
        }
    }
    auto sl=info<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    sl.bindingCount=slots; sl.pBindings=bindings.data();
    VkDescriptorSetLayout setLayout{};
    VK(vkCreateDescriptorSetLayout(device,&sl,nullptr,&setLayout));
    VkDescriptorPoolSize sz[]={{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,8},{bindings[8].descriptorType,8}};
    auto dpi=info<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    dpi.maxSets=1; dpi.poolSizeCount=2; dpi.pPoolSizes=sz;
    VkDescriptorPool pool{};
    VK(vkCreateDescriptorPool(device,&dpi,nullptr,&pool));
    auto alloc=info<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    alloc.descriptorPool=pool; alloc.descriptorSetCount=1; alloc.pSetLayouts=&setLayout;
    VkDescriptorSet set{};
    VK(vkAllocateDescriptorSets(device,&alloc,&set));
    for(unsigned i=0;i<buffers;++i) {
        unsigned slot=unique || !i ? i : 1;
        VkDescriptorBufferInfo desc{bufs[slot],0,1024};
        auto w=info<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        w.dstSet=set; w.dstBinding=i; w.descriptorType=bindings[i].descriptorType;
        w.descriptorCount=1; w.pBufferInfo=&desc;
        vkUpdateDescriptorSets(device,1,&w,0,nullptr);
    }
    if (sampled) {
        for (unsigned i=0; i<textures; ++i) {
            VkDescriptorImageInfo desc{sampler,views[unique ? i : 0],VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            auto w=info<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
            w.dstSet=set; w.dstBinding=buffers+i;
            w.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w.descriptorCount=1; w.pImageInfo=&desc;
            vkUpdateDescriptorSets(device,1,&w,0,nullptr);
        }
    }
    VkPushConstantRange range{stage,0,128};
    auto l=info<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    l.pushConstantRangeCount=1; l.pPushConstantRanges=&range;
    l.setLayoutCount=1; l.pSetLayouts=&setLayout;
    VkPipelineLayout layout{};
    VK(vkCreatePipelineLayout(device,&l,nullptr,&layout));
    std::ifstream in(argv[2],std::ios::binary|std::ios::ate);
    std::streamoff bytes=in.tellg();
    REQUIRE(bytes>=20 && bytes<=65536 && !(bytes%4));
    std::vector<uint32_t> code(bytes/4);
    in.seekg(0); in.read(reinterpret_cast<char*>(code.data()),bytes);
    REQUIRE(in.good() && code.front()==0x07230203);
    auto sci=info<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    sci.codeSize=bytes; sci.pCode=code.data();
    VkShaderModule module{};
    VK(vkCreateShaderModule(device,&sci,nullptr,&module));
    auto ci=info<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
    ci.layout=layout;
    ci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    ci.stage.module=module; ci.stage.stage=stage; ci.stage.pName="main";
    VkPipeline pipe{};
    VK(vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&ci,nullptr,&pipe));
    auto cpi=info<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    cpi.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool cmds{};
    VK(vkCreateCommandPool(device,&cpi,nullptr,&cmds));
    auto cai=info<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    cai.commandPool=cmds; cai.commandBufferCount=1;
    VkCommandBuffer cb{};
    VK(vkAllocateCommandBuffers(device,&cai,&cb));
    auto begin=info<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    const unsigned rounds=std::getenv("TIME_RECORDING") ? 35 : 2;
    for(unsigned round=0;round<rounds;++round) {
        VK(vkBeginCommandBuffer(cb,&begin));
        vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipe);
        vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);
        using Clock=std::chrono::steady_clock;
        const auto start=Clock::now();
        for(int i=0;i<count;++i) {
            const unsigned x=i;
            vkCmdPushConstants(cb,layout,stage,0,4,&x);
            vkCmdDispatch(cb,1,1,1);
        }
        const auto delta=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start);
        VK(vkEndCommandBuffer(cb));
        VK(vkResetCommandBuffer(cb,0));
        if (round>=4) std::printf("TIME %u %lld\n",round,static_cast<long long>(delta.count()));
    }
    vkDestroyCommandPool(device,cmds,nullptr);
    vkDestroyPipeline(device,pipe,nullptr);
    vkDestroyShaderModule(device,module,nullptr);
    vkDestroyPipelineLayout(device,layout,nullptr);
    vkDestroyDescriptorPool(device,pool,nullptr);
    vkDestroyDescriptorSetLayout(device,setLayout,nullptr);
    for(unsigned i=0;i<buffers;++i) {
        vkDestroyBuffer(device,bufs[i],nullptr);
        vkFreeMemory(device,backing[i],nullptr);
    }
    if (sampled) {
        vkDestroySampler(device,sampler,nullptr);
        for (unsigned i=0; i<textures; ++i) {
            vkDestroyImageView(device,views[i],nullptr);
            vkDestroyImage(device,images[i],nullptr);
            vkFreeMemory(device,backing[buffers+i],nullptr);
        }
    }
    vkDestroyDevice(device,nullptr);
    vkDestroyInstance(instance,nullptr);
    dlclose(driver);
    std::printf("RECORDED mode=%s count=%d resets=%u submissions=0\n",mode.c_str(),count,rounds);
}

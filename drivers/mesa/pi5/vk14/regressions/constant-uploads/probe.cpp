// SPDX-License-Identifier: MIT
// Record only. No Vulkan queue is acquired and no work is submitted.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <array>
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
    const bool fail=mode=="failure";
    REQUIRE(fail || mode=="repeat" || mode=="change" || mode=="split" || mode=="equal" || mode=="grow");
    const int count=std::atoi(argv[4]);
    REQUIRE(count>0 && count<=1024);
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
    auto bi=info<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    bi.size=128; bi.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VkBuffer buf{};
    VK(vkCreateBuffer(device,&bi,nullptr,&buf));
    VkMemoryRequirements mr{};
    vkGetBufferMemoryRequirements(device,buf,&mr);
    VkPhysicalDeviceMemoryProperties mem{};
    vkGetPhysicalDeviceMemoryProperties(pd,&mem);
    auto ai=info<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    ai.allocationSize=mr.size;
    REQUIRE(mr.memoryTypeBits);
    ai.memoryTypeIndex=__builtin_ctz(mr.memoryTypeBits);
    REQUIRE(ai.memoryTypeIndex<mem.memoryTypeCount);
    VkDeviceMemory backing{};
    VK(vkAllocateMemory(device,&ai,nullptr,&backing));
    VK(vkBindBufferMemory(device,buf,backing,0));
    const auto type=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    const auto stage=VK_SHADER_STAGE_COMPUTE_BIT;
    const VkDescriptorSetLayoutBinding binding{0,type,1,stage,nullptr};
    auto sl=info<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    sl.bindingCount=1; sl.pBindings=&binding;
    VkDescriptorSetLayout setLayout{};
    VK(vkCreateDescriptorSetLayout(device,&sl,nullptr,&setLayout));
    VkDescriptorPoolSize sz{type,1};
    auto dpi=info<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    dpi.maxSets=1; dpi.poolSizeCount=1; dpi.pPoolSizes=&sz;
    VkDescriptorPool pool{};
    VK(vkCreateDescriptorPool(device,&dpi,nullptr,&pool));
    auto alloc=info<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    alloc.descriptorPool=pool; alloc.descriptorSetCount=1; alloc.pSetLayouts=&setLayout;
    VkDescriptorSet set{};
    VK(vkAllocateDescriptorSets(device,&alloc,&set));
    VkDescriptorBufferInfo desc{buf,0,128};
    auto w=info<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    w.dstSet=set; w.descriptorType=type; w.descriptorCount=1; w.pBufferInfo=&desc;
    vkUpdateDescriptorSets(device,1,&w,0,nullptr);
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
    for(unsigned round=0;round<2;++round) {
        VK(vkBeginCommandBuffer(cb,&begin));
        vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipe);
        vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);
        std::array<uint32_t,32> data{};
        for(int i=0;i<count;++i) {
            if (mode=="grow") {
                // Increase the defined prefix, including a four-byte increment.
                // One workgroup reads only the first eight initialized words.
                constexpr unsigned prefix[] = {32,36,68,100};
                data.fill(1000+i);
                vkCmdPushConstants(cb,layout,stage,0,i<4 ? prefix[i] : 128,data.data());
            } else if (mode=="split") {
                if (i==0) {
                    data[0]=31;
                    vkCmdPushConstants(cb,layout,stage,0,4,data.data());
                    vkCmdPushConstants(cb,layout,stage,4,124,data.data()+1);
                } else {
                    auto slot=i%32;
                    data[slot]=1000+i;
                    vkCmdPushConstants(cb,layout,stage,slot*4,4,&data[slot]);
                }
            } else if (!i || mode!="repeat") {
                if (mode=="change" || fail) data.fill(1000+i);
                vkCmdPushConstants(cb,layout,stage,0,128,data.data());
            }
            vkCmdDispatch(cb,mode=="grow" ? 1 : 4,1,1);
        }
        auto result=vkEndCommandBuffer(cb);
        REQUIRE(result==(fail ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS));
        VK(vkResetCommandBuffer(cb,0));
    }
    vkDestroyCommandPool(device,cmds,nullptr);
    vkDestroyPipeline(device,pipe,nullptr);
    vkDestroyShaderModule(device,module,nullptr);
    vkDestroyPipelineLayout(device,layout,nullptr);
    vkDestroyDescriptorPool(device,pool,nullptr);
    vkDestroyDescriptorSetLayout(device,setLayout,nullptr);
    vkDestroyBuffer(device,buf,nullptr);
    vkFreeMemory(device,backing,nullptr);
    vkDestroyDevice(device,nullptr);
    vkDestroyInstance(instance,nullptr);
    dlclose(driver);
    std::printf("RECORDED mode=%s count=%d resets=2 submissions=0\n",mode.c_str(),count);
}

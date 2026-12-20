// SPDX-License-Identifier: MIT
// No-device queue trace only. Separate binary. Never stage on the Pi.

#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <unistd.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cstdint>
#include <array>
#include <vector>
#define MUST(t) do {if(!(t)){fprintf(stderr,"REJECT %d %s\n",__LINE__,#t);return 2;}}while(0)
#define OK(t) do {VkResult rc=(t);if(rc!=VK_SUCCESS){fprintf(stderr,"VK %d %s %d\n",__LINE__,#t,int(rc));return 3;}}while(0)


#include "work.hpp"
struct Trace {
    static constexpr bool trace_only=true;
    bool observe(unsigned,unsigned) const {return true;}
};
int main(){
    MUST(access("/dev/dri",F_OK)==-1 && errno==ENOENT);
    alarm(30);
    VkApplicationInfo app{};app.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName="record";app.apiVersion=VK_API_VERSION_1_2;
    VkInstanceCreateInfo ic{};ic.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;ic.pApplicationInfo=&app;
    VkInstance inst{};OK(vkCreateInstance(&ic,nullptr,&inst));

    uint32_t count=1;VkPhysicalDevice pd{};OK(vkEnumeratePhysicalDevices(inst,&count,&pd));
    MUST(count==1&&pd);VkPhysicalDeviceProperties props{};vkGetPhysicalDeviceProperties(pd,&props);
    printf("DEVICE name=%s vendor=%x api=%u.%u.%u driver=%u\n",props.deviceName,props.vendorID,
           VK_VERSION_MAJOR(props.apiVersion),VK_VERSION_MINOR(props.apiVersion),VK_VERSION_PATCH(props.apiVersion),props.driverVersion);

    MUST(props.vendorID==0x14e4 && !strncmp(props.deviceName,"V3D",3) && getenv("LD_PRELOAD") && strstr(getenv("LD_PRELOAD"),"libv3d_noop_drm_shim.so"));
    count=0;vkGetPhysicalDeviceQueueFamilyProperties(pd,&count,nullptr);MUST(count&&count<32);
    std::vector<VkQueueFamilyProperties> q(count);vkGetPhysicalDeviceQueueFamilyProperties(pd,&count,q.data());
    uint32_t family=0;while(family<count && !(q[family].queueFlags&VK_QUEUE_COMPUTE_BIT))family++;MUST(family<count);
    float priority=0.5f;
    VkDeviceQueueCreateInfo qc{};qc.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qc.queueFamilyIndex=family;qc.queueCount=1;qc.pQueuePriorities=&priority;
    VkDeviceCreateInfo dc{};dc.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;dc.queueCreateInfoCount=1;dc.pQueueCreateInfos=&qc;
    MUST(props.apiVersion>=VK_API_VERSION_1_2);
    VkPhysicalDeviceDescriptorIndexingFeatures indexing{};
    MUST(enable_texel_indexing(pd,indexing));
    dc.pNext=&indexing;

    VkDevice dev{};OK(vkCreateDevice(pd,&dc,nullptr,&dev));

    if(test_uniforms(pd,dev,family,Trace{})!=0)return 4;
    vkDestroyDevice(dev,nullptr);
    vkDestroyInstance(inst,nullptr);
    puts("SHIM_RECORD_ONLY");
}

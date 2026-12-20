// SPDX-License-Identifier: MIT
// Private native trial. Requires an independently verified and isolated parent.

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
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include "seal.hpp"
extern bool bind_physical();
extern bool bind_logical();
extern bool stage_checkpoint(unsigned, unsigned);
static constexpr const char *manifest="/run/command-clear40/icd.json";
static constexpr const char *driver="/run/command-clear40/driver.so";
// The trusted parent verifies hashes and binds these two files read-only.
// Confirm the executable mapping matches the sealed inode, not just its name.
static bool mapped(){
    struct stat s{};
    if (!stage40::verify() || lstat(driver,&s)) return false;
    std::ifstream f("/proc/self/maps");
    std::string line;
    while(std::getline(f,line)){
        char perm[5]{};
        unsigned maj=0,min=0;
        unsigned long long ino=0;
        int at=0;
        if(sscanf(line.c_str(),"%*s %4s %*s %x:%x %llu %n",perm,&maj,&min,&ino,&at)==4 &&
           !strcmp(perm,"r-xp") && s.st_ino==ino && major(s.st_dev)==maj && minor(s.st_dev)==min &&
           at>0 && !strcmp(driver,line.c_str()+at)) return true;
    }
    return false;
}

struct Hardware {
    static constexpr bool trace_only=false;
    bool observe(unsigned run,unsigned phase) const {
        return mapped() && stage_checkpoint(run,phase);
    }
};
int main(int n,char**){
    setvbuf(stdout,nullptr,_IOLBF,0);
    struct stat r{};
    if(n!=1 || lstat("/dev/dri/renderD128",&r) || !S_ISCHR(r.st_mode) ||
       r.st_rdev!=makedev(226,128) || !geteuid() || getuid()!=geteuid())return 64;
    MUST(getenv("VK_DRIVER_FILES") && !strcmp(getenv("VK_DRIVER_FILES"),manifest));
    for(auto var:{"VK_ICD_FILENAMES","VK_ADD_DRIVER_FILES","VK_INSTANCE_LAYERS","VK_LAYER_PATH",
                  "VK_DEVICE_SELECT","MESA_VK_DEVICE_SELECT","LD_PRELOAD","LD_AUDIT","MESA_VK_VERSION_OVERRIDE"})
        MUST(!getenv(var));
    MUST(stage40::verify());
    alarm(45);
    VkApplicationInfo app{};app.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName="command-texel";app.apiVersion=VK_API_VERSION_1_2;
    VkInstanceCreateInfo ic{};ic.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;ic.pApplicationInfo=&app;
    VkInstance inst{};OK(vkCreateInstance(&ic,nullptr,&inst));

    uint32_t count=1;VkPhysicalDevice pd{};OK(vkEnumeratePhysicalDevices(inst,&count,&pd));
    MUST(count==1&&pd);VkPhysicalDeviceProperties props{};vkGetPhysicalDeviceProperties(pd,&props);
    printf("DEVICE name=%s vendor=%x api=%u.%u.%u driver=%u\n",props.deviceName,props.vendorID,
           VK_VERSION_MAJOR(props.apiVersion),VK_VERSION_MINOR(props.apiVersion),VK_VERSION_PATCH(props.apiVersion),props.driverVersion);
    MUST(props.deviceType==VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU&&
         props.vendorID==0x14e4&&!strcmp(props.deviceName,"V3D 7.1.10.2")&&
         props.apiVersion>=VK_API_VERSION_1_2 && mapped());
    VkPhysicalDeviceDrmPropertiesEXT drm{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRM_PROPERTIES_EXT};
    VkPhysicalDeviceProperties2 props2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&drm};
    vkGetPhysicalDeviceProperties2(pd,&props2);
    MUST(drm.hasRender&&drm.renderMajor==226&&drm.renderMinor==128);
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
    MUST(bind_physical());
    VkDevice dev{};OK(vkCreateDevice(pd,&dc,nullptr,&dev));
    MUST(bind_logical());


    puts("CLEAR_READY");
    MUST(sleep(2)==0 && mapped());
    if (test_uniforms(pd,dev,family,Hardware{})!=0) return 4;
    MUST(mapped());
    puts("CLEAR_OBSERVE");
    MUST(sleep(2)==0 && mapped());
    vkDestroyDevice(dev,nullptr);
    vkDestroyInstance(inst,nullptr);
    puts("TEXEL_PASS");
    return 0;
}

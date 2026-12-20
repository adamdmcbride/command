// SPDX-License-Identifier: MIT
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <link.h>
#include <sys/stat.h>
#include <unistd.h>

constexpr char vendor[] = "/run/command-cl31/driver.so";
struct Seen {int vendor=0, loader=0; bool broken=false;};
static int record(dl_phdr_info* obj,size_t,void* ptr) {
    auto &seen=*static_cast<Seen*>(ptr);
    const char *name=obj->dlpi_name;
    if(!name || !*name) return 0;
    puts(name);
    if (strstr(name,"libOpenCL.so.")) ++seen.loader;
    struct stat want{},actual{};
    if (stat(vendor,&want)) seen.broken=true;
    if (!stat(name,&actual) && want.st_dev==actual.st_dev && want.st_ino==actual.st_ino) {
        if(strcmp(name,vendor))seen.broken=true;
        ++seen.vendor;
    }
    return 0;
}
int main(){
    for(char** p=environ;*p;p++) if (!strncmp(*p,"LD_",3))return 64;
    struct stat st{};
    if(!lstat("/dev/dri",&st))return 65;
    cl_uint count=0;
    cl_platform_id platform=nullptr;
    auto result=clGetPlatformIDs(1,&platform,&count);
    printf("GET_PLATFORMS status=%d count=%u\n",result,count);
    Seen seen;
    dl_iterate_phdr(record,&seen);
    if (seen.vendor!=1 || seen.loader!=1 || seen.broken) return 66;
    if(result || count!=1 || !platform) return 67;
    char name[128]={};
    if(clGetPlatformInfo(platform,CL_PLATFORM_NAME,sizeof(name),name,nullptr) || strcmp(name,"rusticl"))return 68;
    cl_uint devices=0;
    if(clGetDeviceIDs(platform,CL_DEVICE_TYPE_ALL,0,nullptr,&devices)!=CL_DEVICE_NOT_FOUND || devices) return 69;
    puts("ICD_PASS vendor=rusticl devices=0");
}

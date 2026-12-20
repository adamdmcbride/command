// SPDX-License-Identifier: MIT
// Offline-only SDK initialization probe. Never part of the Pi payload.
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <sys/stat.h>
#include <link.h>
#include <cerrno>

#define REQUIRE(x) do { if (!(x)) { fprintf(stderr, "REFUSE %d %s\n",__LINE__, #x); return 1; } } while (0)

static int identity(dl_phdr_info *m,size_t,void *ctx) {
   const char *name=m->dlpi_name;
   auto& refs=*static_cast<int*>(ctx);
   struct stat wanted{}, found{};
   if(!stat(getenv("EXPECTED_DRIVER"),&wanted) && !stat(name,&found) &&
      wanted.st_dev==found.st_dev && wanted.st_ino==found.st_ino) refs++;
   return 0;
}
constexpr char source[] = R"CLC(
kernel void tagged(global uint *out, uint stamp) {
    uint i = (uint)get_global_id(0);
    out[4 + i] = (stamp << 24) | (i << 8) | ((i * 37u + stamp) & 255u);
}
)CLC";


constexpr char functions[]=R"CLC(
kernel void mathcheck(global float *out, global float *in) {
   size_t i = get_global_id(0);
   out[i] = sin(in[i]) + erf(in[i]) + pow(fabs(in[i]), 0.75f);
}
)CLC";

int main(int argc,char**argv) {
   REQUIRE(argc==1 || (argc==2 && !strcmp(argv[1],"compile")));
   struct stat st{};
   REQUIRE(lstat("/dev/dri",&st)<0 && errno==ENOENT);
   REQUIRE(getenv("LD_PRELOAD") && strstr(getenv("LD_PRELOAD"),"libv3d_noop_drm_shim.so"));
   REQUIRE(getenv("EXPECTED_DRIVER") && getenv("OCL_ICD_VENDORS"));
   cl_platform_id platform{};cl_uint n=0;
   REQUIRE(!clGetPlatformIDs(1,&platform,&n) && n==1);
   char name[256]{};
   REQUIRE(!clGetPlatformInfo(platform,CL_PLATFORM_NAME,sizeof(name),name,nullptr) && !strcmp(name,"rusticl"));
   cl_device_id d{};
   REQUIRE(!clGetDeviceIDs(platform,CL_DEVICE_TYPE_ALL,1,&d,&n) && n==1);
   REQUIRE(!clGetDeviceInfo(d,CL_DEVICE_NAME,sizeof(name),name,nullptr) && !strcmp(name,"V3D 7.1.10.2"));
   REQUIRE(!clGetDeviceInfo(d,CL_DEVICE_VERSION,sizeof(name),name,nullptr) && !strncmp(name,"OpenCL 3.1 ",11));
   REQUIRE(!clGetDeviceInfo(d,CL_DEVICE_PROFILE,sizeof(name),name,nullptr) && !strcmp(name,"FULL_PROFILE"));
   cl_device_type t=0;
   REQUIRE(!clGetDeviceInfo(d,CL_DEVICE_TYPE,sizeof(t),&t,nullptr) && t==CL_DEVICE_TYPE_GPU);
   cl_uint vendor=0;
   REQUIRE(!clGetDeviceInfo(d,CL_DEVICE_VENDOR_ID,sizeof(vendor),&vendor,nullptr) && vendor==0x14e4);
   int mapped=0;dl_iterate_phdr(identity,&mapped);REQUIRE(mapped==1);
   cl_int err=0;
   auto ctx=clCreateContext(nullptr,1,&d,nullptr,nullptr,&err);REQUIRE(ctx && !err);
   puts("INIT_OK platform=rusticl shim=V3D-7.1.10.2 mapped=1");fflush(stdout);
   if(argc==2) for(auto code : {source,functions}) {
      printf("BUILD_START %s\n",code==source?"tagged":"mathcheck");fflush(stdout);
      auto program=clCreateProgramWithSource(ctx,1,&code,nullptr,&err);
      REQUIRE(program && !err);
      err=clBuildProgram(program,1,&d,"-cl-std=CL3.0",nullptr,nullptr);
      char log[4096]={};
      REQUIRE(!clGetProgramBuildInfo(program,d,CL_PROGRAM_BUILD_LOG,sizeof(log),log,nullptr));
      if (*log) fprintf(stderr,"BUILD %s\n",log);
      REQUIRE(!err);
      auto k=clCreateKernel(program,code==source?"tagged":"mathcheck",&err);
      REQUIRE(k && !err);
      REQUIRE(!clReleaseKernel(k));
      REQUIRE(!clReleaseProgram(program));
   }
   REQUIRE(!clReleaseContext(ctx));
   if(argc==1) puts("CONTEXT_RELEASED dispatches=0 readbacks=0");
   else puts("COMPILE_OK kernels=2 dispatches=0 readbacks=0");
}

// Pi: builds each SPIR-V module given on the command line with clCreateProgramWithIL + clBuildProgram on the first
// GPU device and prints the result and build log, then creates every kernel and queries its work-group size,
// which makes the driver compile the kernel (the launch-time compile), so backend failures show too.
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
int main(int argc, char** argv) {
    cl_platform_id p; cl_device_id d; clGetPlatformIDs(1, &p, nullptr); clGetDeviceIDs(p, CL_DEVICE_TYPE_GPU, 1, &d, nullptr);
    char il[512] = {}; clGetDeviceInfo(d, CL_DEVICE_IL_VERSION, sizeof il, il, nullptr); std::printf("IL: %s\n", il);
    cl_int e; cl_context ctx = clCreateContext(nullptr, 1, &d, nullptr, nullptr, &e);
    for (int i = 1; i < argc; i++) {
        std::ifstream f(argv[i], std::ios::binary); std::vector<char> b((std::istreambuf_iterator<char>(f)), {});
        cl_program pr = clCreateProgramWithIL(ctx, b.data(), b.size(), &e);
        cl_int be = e ? e : clBuildProgram(pr, 1, &d, "", nullptr, nullptr);
        std::string log(1 << 16, '\0'); size_t n = 0;
        if (pr) clGetProgramBuildInfo(pr, d, CL_PROGRAM_BUILD_LOG, log.size(), log.data(), &n);
        std::printf("%s %s create=%d build=%d log: %.*s\n", be ? "FAIL" : "OK", argv[i], e, be, int(n ? n - 1 : 0), log.c_str());
        if (!be) {
            cl_uint nk = 0; clCreateKernelsInProgram(pr, 0, nullptr, &nk);
            std::vector<cl_kernel> ks(nk); clCreateKernelsInProgram(pr, nk, ks.data(), nullptr);
            for (cl_kernel k : ks) {
                char nm[256] = {}; clGetKernelInfo(k, CL_KERNEL_FUNCTION_NAME, sizeof nm, nm, nullptr);
                size_t wg = 0; cl_ulong pm = 0;
                cl_int ke = clGetKernelWorkGroupInfo(k, d, CL_KERNEL_WORK_GROUP_SIZE, sizeof wg, &wg, nullptr);
                clGetKernelWorkGroupInfo(k, d, CL_KERNEL_PRIVATE_MEM_SIZE, sizeof pm, &pm, nullptr);
                std::printf("  %s kernel %s wg=%zu private=%llu err=%d\n", ke || !wg ? "FAIL" : "OK", nm, wg, (unsigned long long)pm, ke);
                clReleaseKernel(k);
            }
        }
        if (pr) clReleaseProgram(pr);
    }
}

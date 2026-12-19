// Pi: builds each SPIR-V module given on the command line with clCreateProgramWithIL + clBuildProgram on the first
// GPU device and prints the result and build log. Used to find which SPIR-V construct rusticl rejects.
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
        if (pr) clReleaseProgram(pr);
    }
}

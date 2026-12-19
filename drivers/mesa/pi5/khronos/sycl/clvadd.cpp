// Pi: plain OpenCL vector add on the rusticl kit, three ways: OpenCL C source in a cl_mem buffer, OpenCL C in
// coarse-grained SVM (map/unmap), and the same SVM path with a global offset. Prints first values and PASS/FAIL.
// Build: g++ -std=c++20 -I<CL headers> clvadd.cpp -lOpenCL
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <cstdio>
#include <vector>
static const char* src = "kernel void vadd(global const float* a, global const float* b, global float* c)"
                         "{ size_t i = get_global_id(0); c[i] = a[i] + b[i]; }";
static int check(const char* what, const float* c, size_t n, size_t off) {
    size_t bad = 0; for (size_t i = off; i < n; i++) bad += c[i] != 3.0f * float(i);
    std::printf("%s %s: c[0..3]=%g %g %g %g (%zu bad of %zu)\n", bad ? "FAIL" : "PASS", what, c[0], c[1], c[2], c[3], bad, n - off);
    return bad != 0;
}
int main() {
    cl_platform_id p; cl_device_id d; clGetPlatformIDs(1, &p, nullptr); clGetDeviceIDs(p, CL_DEVICE_TYPE_GPU, 1, &d, nullptr);
    char name[256]; clGetDeviceInfo(d, CL_DEVICE_NAME, sizeof name, name, nullptr); std::printf("device %s\n", name);
    cl_int e; cl_context ctx = clCreateContext(nullptr, 1, &d, nullptr, nullptr, &e);
    cl_command_queue q = clCreateCommandQueueWithProperties(ctx, d, nullptr, &e);
    cl_program pr = clCreateProgramWithSource(ctx, 1, &src, nullptr, &e); e = clBuildProgram(pr, 1, &d, "", nullptr, nullptr);
    if (e) { std::printf("build failed %d\n", e); return 2; }
    cl_kernel k = clCreateKernel(pr, "vadd", &e);
    const size_t n = 1 << 20; int fails = 0;
    std::vector<float> a(n), b(n), c(n);
    for (size_t i = 0; i < n; i++) { a[i] = float(i); b[i] = 2.0f * float(i); }
    cl_mem A = clCreateBuffer(ctx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, n * 4, a.data(), &e);
    cl_mem B = clCreateBuffer(ctx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, n * 4, b.data(), &e);
    cl_mem C = clCreateBuffer(ctx, CL_MEM_WRITE_ONLY, n * 4, nullptr, &e);
    clSetKernelArg(k, 0, sizeof A, &A); clSetKernelArg(k, 1, sizeof B, &B); clSetKernelArg(k, 2, sizeof C, &C);
    e = clEnqueueNDRangeKernel(q, k, 1, nullptr, &n, nullptr, 0, nullptr, nullptr);
    clEnqueueReadBuffer(q, C, CL_TRUE, 0, n * 4, c.data(), 0, nullptr, nullptr);
    fails += check("cl_mem buffers", c.data(), n, 0);
    for (size_t off : {size_t(0), size_t(256)}) {
        float* sa = static_cast<float*>(clSVMAlloc(ctx, CL_MEM_READ_WRITE, n * 4, 0));
        float* sb = static_cast<float*>(clSVMAlloc(ctx, CL_MEM_READ_WRITE, n * 4, 0));
        float* sc = static_cast<float*>(clSVMAlloc(ctx, CL_MEM_READ_WRITE, n * 4, 0));
        clEnqueueSVMMap(q, CL_TRUE, CL_MAP_WRITE, sa, n * 4, 0, nullptr, nullptr);
        clEnqueueSVMMap(q, CL_TRUE, CL_MAP_WRITE, sb, n * 4, 0, nullptr, nullptr);
        clEnqueueSVMMap(q, CL_TRUE, CL_MAP_WRITE, sc, n * 4, 0, nullptr, nullptr);
        for (size_t i = 0; i < n; i++) { sa[i] = a[i]; sb[i] = b[i]; sc[i] = -1.0f; }
        clEnqueueSVMUnmap(q, sa, 0, nullptr, nullptr); clEnqueueSVMUnmap(q, sb, 0, nullptr, nullptr); clEnqueueSVMUnmap(q, sc, 0, nullptr, nullptr);
        clSetKernelArgSVMPointer(k, 0, sa); clSetKernelArgSVMPointer(k, 1, sb); clSetKernelArgSVMPointer(k, 2, sc);
        size_t gs = n - off;
        e = clEnqueueNDRangeKernel(q, k, 1, off ? &off : nullptr, &gs, nullptr, 0, nullptr, nullptr);
        clEnqueueSVMMap(q, CL_TRUE, CL_MAP_READ, sc, n * 4, 0, nullptr, nullptr);
        fails += check(off ? "coarse SVM + global offset 256" : "coarse SVM", sc, n, off);
        clEnqueueSVMUnmap(q, sc, 0, nullptr, nullptr); clFinish(q);
        clSVMFree(ctx, sa); clSVMFree(ctx, sb); clSVMFree(ctx, sc);
    }
    return fails;
}

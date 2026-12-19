// SPDX-License-Identifier: MIT
// cbpf: printf from a kernel recorded in a cl_khr_command_buffer, enqueued 3 times (as the
// CTS command_buffer printf test). Counts the characters printed per pass.
#define CL_TARGET_OPENCL_VERSION 300
#define CL_ENABLE_BETA_EXTENSIONS
#include <CL/cl.h>
#include <CL/cl_ext.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { fprintf(stderr, "FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)

static const char *src =
"kernel void print(global char *in, global char *out, global int *offset) {\n"
"  size_t id = get_global_id(0);\n"
"  int ind = offset[0] + offset[1] * id;\n"
"  for (int i = 0; i < offset[1]; i++) { out[ind + i] = in[i]; printf(\"%c\", in[i]); }\n"
"}\n";

int main(void)
{
        cl_platform_id plat; cl_device_id dev; cl_int err;
        CHECK(clGetPlatformIDs(1, &plat, NULL));
        CHECK(clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL));
        cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err); CHECK(err);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &err); CHECK(err);
        cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &err); CHECK(err);
        CHECK(clBuildProgram(p, 1, &dev, NULL, NULL, NULL));
        cl_kernel k = clCreateKernel(p, "print", &err); CHECK(err);
        enum { N = 16384, L = 5 };
        cl_mem in = clCreateBuffer(ctx, CL_MEM_READ_ONLY, 8, NULL, &err); CHECK(err);
        cl_mem out = clCreateBuffer(ctx, CL_MEM_WRITE_ONLY, N * L * 3, NULL, &err); CHECK(err);
        cl_mem off = clCreateBuffer(ctx, CL_MEM_READ_ONLY, 8, NULL, &err); CHECK(err);
        CHECK(clSetKernelArg(k, 0, sizeof in, &in));
        CHECK(clSetKernelArg(k, 1, sizeof out, &out));
        CHECK(clSetKernelArg(k, 2, sizeof off, &off));
        clCreateCommandBufferKHR_fn create = (clCreateCommandBufferKHR_fn)
                clGetExtensionFunctionAddressForPlatform(plat, "clCreateCommandBufferKHR");
        clCommandNDRangeKernelKHR_fn ndr = (clCommandNDRangeKernelKHR_fn)
                clGetExtensionFunctionAddressForPlatform(plat, "clCommandNDRangeKernelKHR");
        clFinalizeCommandBufferKHR_fn fin = (clFinalizeCommandBufferKHR_fn)
                clGetExtensionFunctionAddressForPlatform(plat, "clFinalizeCommandBufferKHR");
        clEnqueueCommandBufferKHR_fn enq = (clEnqueueCommandBufferKHR_fn)
                clGetExtensionFunctionAddressForPlatform(plat, "clEnqueueCommandBufferKHR");
        if (!create || !ndr || !fin || !enq) { printf("FAIL cl_khr_command_buffer entry points missing\n"); return 2; }
        cl_command_buffer_khr cb = create(1, &q, NULL, &err); CHECK(err);
        size_t g = N;
        CHECK(ndr(cb, NULL, NULL, k, 1, NULL, &g, NULL, 0, NULL, NULL, NULL));
        CHECK(fin(cb));
        const char pats[3] = {'a', 'b', 'c'};
        const int lens[3] = {5, 1, 3};
        if (!freopen("cbpf.out", "wt", stdout)) return 2;
        static char pat[3][8];
        static int o[3][2];
        for (int i = 0; i < 3; i++) {
                /* non-blocking writes read host memory when they run: one array per pass */
                for (int j = 0; j < lens[i]; j++) pat[i][j] = pats[i];
                o[i][0] = i * N * L; o[i][1] = lens[i];
                CHECK(clEnqueueWriteBuffer(q, in, CL_FALSE, 0, 8, pat[i], 0, NULL, NULL));
                CHECK(clEnqueueWriteBuffer(q, off, CL_FALSE, 0, 8, o[i], 0, NULL, NULL));
                CHECK(enq(0, NULL, cb, 0, NULL, NULL));
        }
        fflush(stdout);
        CHECK(clFinish(q));
        fflush(stdout);
        fclose(stdout);
        FILE *f = fopen("cbpf.out", "r");
        long cnt[3] = {0}, other = 0; int c;
        while ((c = fgetc(f)) != EOF) { if (c >= 'a' && c <= 'c') cnt[c - 'a']++; else other++; }
        fprintf(stderr, "CBPF a=%ld (want %d) b=%ld (want %d) c=%ld (want %d) other=%ld\n",
                cnt[0], N * 5, cnt[1], N * 1, cnt[2], N * 3, other);
        return 0;
}

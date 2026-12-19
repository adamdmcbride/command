// SPDX-License-Identifier: MIT
// dse: OpenCL device-side enqueue on the GPU. A parent kernel enqueues a block kernel that
// captures a value, a second block with a local-memory argument that waits on the first one's
// event, and the second block enqueues a grandchild. The host checks every element and the
// enqueue return codes. Prints "DSE wrong=N" (0 = right).
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)

#define N 256
static const char *src =
"kernel void parent(global int *out, global int *res, int v)\n"
"{\n"
"  if (get_global_id(0) != 0) return;\n"
"  queue_t q = get_default_queue();\n"
"  clk_event_t e;\n"
"  res[0] = enqueue_kernel(q, CLK_ENQUEUE_FLAGS_WAIT_KERNEL, ndrange_1D(256, 32), 0, NULL, &e,\n"
"            ^{ out[get_global_id(0)] = v + (int)get_global_id(0); });\n"
"  res[1] = enqueue_kernel(q, CLK_ENQUEUE_FLAGS_NO_WAIT, ndrange_1D(256, 64), 1, &e, NULL,\n"
"            ^(local void *p) {\n"
"              local int *l = (local int *)p;\n"
"              l[get_local_id(0)] = out[get_global_id(0)];\n"
"              barrier(CLK_LOCAL_MEM_FENCE);\n"
"              out[256 + get_global_id(0)] = l[63 - get_local_id(0)] * 2;\n"
"              private size_t gs[2] = {16, 16};\n"
"              if (get_global_id(0) == 0)\n"
"                res[2] = enqueue_kernel(get_default_queue(), CLK_ENQUEUE_FLAGS_WAIT_KERNEL,\n"
"                           ndrange_2D(gs), ^{\n"
"                             out[512 + get_global_id(1) * 16 + get_global_id(0)] = 3; });\n"
"            }, 64u * sizeof(int));\n"
"  res[3] = is_valid_event(e) ? 1 : 0;\n"
"  release_event(e);\n"
"}\n";

int main(void)
{
        cl_platform_id plat; cl_device_id dev; cl_int err;
        CHECK(clGetPlatformIDs(1, &plat, NULL));
        CHECK(clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL));
        cl_device_device_enqueue_capabilities caps = 0;
        CHECK(clGetDeviceInfo(dev, CL_DEVICE_DEVICE_ENQUEUE_CAPABILITIES, sizeof caps, &caps, NULL));
        printf("DSE caps 0x%llx\n", (unsigned long long)caps);
        if (!caps) return 1;
        cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err); CHECK(err);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &err); CHECK(err);
        cl_queue_properties dp[] = {CL_QUEUE_PROPERTIES,
                CL_QUEUE_ON_DEVICE | CL_QUEUE_ON_DEVICE_DEFAULT | CL_QUEUE_OUT_OF_ORDER_EXEC_MODE_ENABLE, 0};
        cl_command_queue dq = clCreateCommandQueueWithProperties(ctx, dev, dp, &err); CHECK(err);
        cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &err); CHECK(err);
        err = clBuildProgram(p, 1, &dev, "-cl-std=CL3.0", NULL, NULL);
        if (err) {
                char log[8192]; clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL);
                printf("BUILD %d\n%s\n", err, log); return 2;
        }
        cl_kernel k = clCreateKernel(p, "parent", &err); CHECK(err);
        cl_mem out = clCreateBuffer(ctx, CL_MEM_READ_WRITE, 768 * sizeof(int), NULL, &err); CHECK(err);
        cl_mem res = clCreateBuffer(ctx, CL_MEM_READ_WRITE, 4 * sizeof(int), NULL, &err); CHECK(err);
        int pat = -1, v = 1000;
        CHECK(clEnqueueFillBuffer(q, out, &pat, sizeof pat, 0, 768 * sizeof(int), 0, NULL, NULL));
        CHECK(clEnqueueFillBuffer(q, res, &pat, sizeof pat, 0, 4 * sizeof(int), 0, NULL, NULL));
        CHECK(clSetKernelArg(k, 0, sizeof out, &out));
        CHECK(clSetKernelArg(k, 1, sizeof res, &res));
        CHECK(clSetKernelArg(k, 2, sizeof v, &v));
        size_t g = 64, l = 64;
        CHECK(clEnqueueNDRangeKernel(q, k, 1, NULL, &g, &l, 0, NULL, NULL));
        int o[768], r[4];
        CHECK(clEnqueueReadBuffer(q, out, CL_TRUE, 0, sizeof o, o, 0, NULL, NULL));
        CHECK(clEnqueueReadBuffer(q, res, CL_TRUE, 0, sizeof r, r, 0, NULL, NULL));
        int wrong = 0;
        for (int i = 0; i < 256; i++) {
                if (o[i] != v + i) wrong++;
                int want = (v + (i / 64) * 64 + 63 - (i % 64)) * 2;
                if (o[256 + i] != want) wrong++;
                if (o[512 + i] != 3) wrong++;
        }
        printf("DSE res %d %d %d %d  out %d %d %d\n", r[0], r[1], r[2], r[3], o[0], o[256], o[512]);
        if (r[0] || r[1] || r[2] || r[3] != 1) wrong++;
        printf("DSE wrong=%d\n", wrong);
        clReleaseCommandQueue(dq);
        return wrong != 0;
}

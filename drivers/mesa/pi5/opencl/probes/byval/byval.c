// SPDX-License-Identifier: MIT
// byval: CTS-style check of SPIR-V FuncParamAttr ByVal on a kernel parameter and on a called
// function's parameter (Physical64 and Physical32 modules). out = {a*3+b, b, a} = {26, 5, 7}; nobyval64.spv (no ByVal: the callee writes the caller's struct) wants {26, 5, 100}.
// Every OpenCL call is checked; a failing module prints the call, its error code and the build
// log, and the next module still runs.
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define CHK(call, what)                                                         \
        do {                                                                    \
                cl_int e_ = (call);                                             \
                if (e_ != CL_SUCCESS) {                                         \
                        printf("BYVAL %s %s=%d FAIL\n", argv[f], what, e_);     \
                        goto fail;                                              \
                }                                                               \
        } while (0)

static void print_log(cl_program pr, cl_device_id d)
{
        size_t n = 0;
        if (!pr || clGetProgramBuildInfo(pr, d, CL_PROGRAM_BUILD_LOG, 0, NULL, &n) || n <= 1)
                return;
        char *log = malloc(n);
        if (log && !clGetProgramBuildInfo(pr, d, CL_PROGRAM_BUILD_LOG, n, log, NULL))
                printf("BYVAL build log:\n%s\n", log);
        free(log);
}

int main(int argc, char **argv)
{
        cl_platform_id p; cl_device_id d; cl_int e; int bad = 0, f = 0;
        setvbuf(stdout, NULL, _IOLBF, 0); /* keep results if a later module crashes */
        if (clGetPlatformIDs(1, &p, NULL) || clGetDeviceIDs(p, CL_DEVICE_TYPE_ALL, 1, &d, NULL)) {
                printf("BYVAL no OpenCL device FAIL\n");
                return 2;
        }
        cl_context ctx = clCreateContext(NULL, 1, &d, NULL, NULL, &e);
        if (e) { printf("BYVAL clCreateContext=%d FAIL\n", e); return 2; }
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, d, NULL, &e);
        if (e) { printf("BYVAL clCreateCommandQueue=%d FAIL\n", e); return 2; }
        for (f = 1; f < argc; f++) {
                cl_program pr = NULL; cl_kernel k = NULL; cl_mem m = NULL;
                static char buf[65536];
                FILE *fp = fopen(argv[f], "rb");
                if (!fp) { printf("BYVAL %s open FAIL\n", argv[f]); bad++; continue; }
                size_t n = fread(buf, 1, sizeof buf, fp); fclose(fp);
                pr = clCreateProgramWithIL(ctx, buf, n, &e);
                CHK(e, "clCreateProgramWithIL");
                e = clBuildProgram(pr, 1, &d, "", NULL, NULL);
                if (e) print_log(pr, d);
                CHK(e, "clBuildProgram");
                k = clCreateKernel(pr, "k", &e);
                if (e) print_log(pr, d);
                CHK(e, "clCreateKernel");
                struct { cl_int a, b; } s = {7, 5};
                cl_int out[4] = {-1, -1, -1, -1};
                m = clCreateBuffer(ctx, CL_MEM_COPY_HOST_PTR, sizeof out, out, &e);
                CHK(e, "clCreateBuffer");
                CHK(clSetKernelArg(k, 0, sizeof s, &s), "clSetKernelArg0");
                CHK(clSetKernelArg(k, 1, sizeof m, &m), "clSetKernelArg1");
                size_t g = 1;
                CHK(clEnqueueNDRangeKernel(q, k, 1, NULL, &g, &g, 0, NULL, NULL), "clEnqueueNDRangeKernel");
                CHK(clEnqueueReadBuffer(q, m, CL_TRUE, 0, sizeof out, out, 0, NULL, NULL), "clEnqueueReadBuffer");
                /* Without ByVal the helper's p->a = 100 lands in the caller's struct: want 100. */
                int want2 = strstr(argv[f], "nobyval") ? 100 : 7;
                int ok = out[0] == 26 && out[1] == 5 && out[2] == want2;
                printf("BYVAL %s out=%d %d %d %s\n", argv[f], out[0], out[1], out[2], ok ? "PASS" : "FAIL");
                bad += !ok;
                goto done;
        fail:
                bad++;
        done:
                if (m) clReleaseMemObject(m);
                if (k) clReleaseKernel(k);
                if (pr) clReleaseProgram(pr);
        }
        printf("BYVAL %s\n", bad ? "FAILED" : "PASSED");
        return bad != 0;
}

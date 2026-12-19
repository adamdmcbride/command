// SPDX-License-Identifier: MIT
// asy2: supergroup diagnosis. Barrier copy through __local (kernel argument vs static array)
// for local sizes 9/39 and group counts 64/1111. Prints wrong counts and the first bad group.
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char *src =
"kernel void ba(const global int *src, global int *dst, local int *loc, int per) {\n"
"  size_t l = get_local_id(0), n = get_local_size(0), g = get_group_id(0);\n"
"  for (int i = l; i < per; i += n) loc[i] = src[g * per + i];\n"
"  barrier(CLK_LOCAL_MEM_FENCE);\n"
"  for (int i = l; i < per; i += n) dst[g * per + i] = loc[per - 1 - i];\n"
"}\n"
"kernel void bs(const global int *src, global int *dst, local int *unused, int per) {\n"
"  local int loc[512];\n"
"  size_t l = get_local_id(0), n = get_local_size(0), g = get_group_id(0);\n"
"  for (int i = l; i < per; i += n) loc[i] = src[g * per + i];\n"
"  barrier(CLK_LOCAL_MEM_FENCE);\n"
"  for (int i = l; i < per; i += n) dst[g * per + i] = loc[per - 1 - i];\n"
"}\n"
"kernel void b1(const global int *src, global int *dst, local int *loc, int per) {\n"
"  size_t l = get_local_id(0), n = get_local_size(0), g = get_group_id(0);\n"
"  loc[l] = src[g * n + l];\n"
"  barrier(CLK_LOCAL_MEM_FENCE);\n"
"  dst[g * n + l] = loc[n - 1 - l];\n"
"}\n";
#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)
int main(int argc, char **argv)
{
        setvbuf(stdout, NULL, _IOLBF, 0);
        /* asy2 [kernel local groups]: run one case only (csdlog packing checks) */
        int one = argc == 4;
        cl_platform_id p; cl_device_id d; cl_int e;
        CHECK(clGetPlatformIDs(1, &p, NULL)); CHECK(clGetDeviceIDs(p, CL_DEVICE_TYPE_ALL, 1, &d, NULL));
        cl_context ctx = clCreateContext(NULL, 1, &d, NULL, NULL, &e); CHECK(e);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, d, NULL, &e); CHECK(e);
        cl_program pr = clCreateProgramWithSource(ctx, 1, &src, NULL, &e); CHECK(e);
        if ((e = clBuildProgram(pr, 1, &d, "-cl-std=CL3.0", NULL, NULL))) {
                static char log[16384]; log[0] = 0;
                clGetProgramBuildInfo(pr, d, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL);
                printf("FAIL build %d\n%s\n", e, log); return 1;
        }
        const char *kn[] = {"ba", "bs", "b1"};
        int ls[] = {9, 39, 16}; size_t gs[] = {1, 2, 7, 64, 1111};
        for (int kk = 0; kk < 3; kk++) {
                if (one && strcmp(argv[1], kn[kk])) continue;
                cl_kernel k = clCreateKernel(pr, kn[kk], &e); CHECK(e);
                for (int li = 0; li < 3; li++) for (int gi = 0; gi < 5; gi++) {
                        if (one && (li || gi)) continue;
                        int l = one ? atoi(argv[2]) : ls[li], per = kk == 2 ? l : 13 * l; size_t groups = one ? strtoul(argv[3], 0, 0) : gs[gi];
                        if (per > 512) per = 512;
                        size_t n = groups * per, g = groups * l, lw = l;
                        cl_int *h = malloc(n * 4), *o = malloc(n * 4);
                        for (size_t i = 0; i < n; i++) h[i] = (cl_int)(i * 2654435761u);
                        if (!h || !o) { printf("FAIL malloc\n"); exit(2); }
                        cl_mem a = clCreateBuffer(ctx, CL_MEM_COPY_HOST_PTR, n * 4, h, &e); CHECK(e);
                        cl_mem b = clCreateBuffer(ctx, CL_MEM_READ_WRITE, n * 4, NULL, &e); CHECK(e);
                        CHECK(clSetKernelArg(k, 0, sizeof a, &a)); CHECK(clSetKernelArg(k, 1, sizeof b, &b));
                        CHECK(clSetKernelArg(k, 2, per * 4, NULL)); CHECK(clSetKernelArg(k, 3, sizeof per, &per));
                        CHECK(e = clEnqueueNDRangeKernel(q, k, 1, NULL, &g, &lw, 0, NULL, NULL));
                        CHECK(clEnqueueReadBuffer(q, b, CL_TRUE, 0, n * 4, o, 0, NULL, NULL));
                        long wrong = 0, first = -1;
                        for (size_t G = 0; G < groups; G++) for (int i = 0; i < per; i++)
                                if (o[G * per + i] != h[G * per + per - 1 - i]) { if (first < 0) first = G; wrong++; }
                        printf("%s l=%d groups=%zu per=%d run=%d wrong=%ld firstgroup=%ld\n", kn[kk], l, groups, per, e, wrong, first);
                        clReleaseMemObject(a); clReleaseMemObject(b); free(h); free(o);
                }
        }
        return 0;
}

// SPDX-License-Identifier: MIT
// asy: async_work_group_copy global->local->global and a plain barrier copy through a __local
// kernel argument, for the work-group sizes where CTS Basic async_copy failed (9, 19, 39) and
// ones that passed (78, 157, 256). Prints one line per case and "ASY wrong=N".
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)
static const char *src =
"kernel void ac(const global int4 *src, global int4 *dst, local int4 *loc, int per_wg) {\n"
"  event_t e = async_work_group_copy(loc, src + get_group_id(0) * per_wg, per_wg, 0);\n"
"  wait_group_events(1, &e);\n"
"  e = async_work_group_copy(dst + get_group_id(0) * per_wg, loc, per_wg, 0);\n"
"  wait_group_events(1, &e);\n"
"}\n"
"kernel void bc(const global int4 *src, global int4 *dst, local int4 *loc, int per_wg) {\n"
"  size_t l = get_local_id(0), n = get_local_size(0), g = get_group_id(0);\n"
"  for (int i = l; i < per_wg; i += n) loc[i] = src[g * per_wg + i];\n"
"  barrier(CLK_LOCAL_MEM_FENCE);\n"
"  for (int i = l; i < per_wg; i += n) dst[g * per_wg + i] = loc[per_wg - 1 - i];\n"
"}\n";
int main(void)
{
        cl_platform_id plat; cl_device_id dev; cl_int err;
        CHECK(clGetPlatformIDs(1, &plat, NULL));
        CHECK(clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL));
        cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err); CHECK(err);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &err); CHECK(err);
        cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &err); CHECK(err);
        CHECK(clBuildProgram(p, 1, &dev, "-cl-std=CL3.0", NULL, NULL));
        static const int lsz[] = {9, 19, 39, 78, 157, 256, 16, 32, 48};
        long total = 0;
        for (int kk = 0; kk < 2; kk++) {
                cl_kernel k = clCreateKernel(p, kk ? "bc" : "ac", &err); CHECK(err);
                for (unsigned c = 0; c < sizeof lsz / sizeof lsz[0]; c++) {
                        int l = lsz[c], per = 13 * l;
                        if (per * 16 > 16384) per = 16384 / 16;
                        size_t groups = 1111, g = groups * l, lw = l, n = groups * per;
                        cl_int *h = malloc(n * 16), *o = malloc(n * 16);
                        for (size_t i = 0; i < n * 4; i++) h[i] = (cl_int)(i * 2654435761u);
                        cl_mem a = clCreateBuffer(ctx, CL_MEM_COPY_HOST_PTR, n * 16, h, &err); CHECK(err);
                        cl_mem b = clCreateBuffer(ctx, CL_MEM_READ_WRITE, n * 16, NULL, &err); CHECK(err);
                        CHECK(clSetKernelArg(k, 0, sizeof a, &a));
                        CHECK(clSetKernelArg(k, 1, sizeof b, &b));
                        CHECK(clSetKernelArg(k, 2, per * 16, NULL));
                        CHECK(clSetKernelArg(k, 3, sizeof per, &per));
                        CHECK(clEnqueueNDRangeKernel(q, k, 1, NULL, &g, &lw, 0, NULL, NULL));
                        CHECK(clEnqueueReadBuffer(q, b, CL_TRUE, 0, n * 16, o, 0, NULL, NULL));
                        long wrong = 0, first = -1;
                        for (size_t gi = 0; gi < groups; gi++)
                                for (int i = 0; i < per; i++) {
                                        size_t si = gi * per + (kk ? per - 1 - i : i), di = gi * per + i;
                                        for (int w = 0; w < 4; w++)
                                                if (o[di * 4 + w] != h[si * 4 + w]) { if (first < 0) first = di; wrong++; }
                                }
                        printf("%s local %d per_wg %d: wrong=%ld first=%ld (group %ld)\n", kk ? "barrier" : "async", l, per, wrong, first, first < 0 ? -1 : first / per);
                        total += wrong;
                        clReleaseMemObject(a); clReleaseMemObject(b); free(h); free(o);
                }
        }
        printf("ASY wrong=%ld\n", total);
        return 0;
}

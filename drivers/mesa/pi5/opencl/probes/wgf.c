// SPDX-License-Identifier: MIT
// wgf: work-group collective functions (__opencl_c_work_group_collective_functions) on the
// GPU: reduce/scan add, min, max for int, uint, long and float, broadcast, all, any, for
// several work-group sizes (with a non-uniform last group). Host-checked.
// Prints one line per case and "WGF wrong=N".
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)
#define NF 12

static const char *src =
"kernel void wgf(global const int *in, global long *out) {\n"
"  size_t g = get_global_id(0);\n"
"  int v = in[g];\n"
"  global long *o = out + g * 12;\n"
"  o[0] = work_group_reduce_add(v);\n"
"  o[1] = work_group_scan_inclusive_add(v);\n"
"  o[2] = work_group_scan_exclusive_add(v);\n"
"  o[3] = work_group_reduce_min(v);\n"
"  o[4] = work_group_reduce_max((uint)v);\n"
"  o[5] = work_group_scan_inclusive_max(v);\n"
"  o[6] = work_group_reduce_add((long)v * 1000000007L);\n"
"  o[7] = (long)work_group_reduce_add((float)(v & 15));\n"
"  o[8] = work_group_broadcast(v, get_local_size(0) / 2);\n"
"  o[9] = work_group_all(v > -1000);\n"
"  o[10] = work_group_any(v == 77);\n"
"  o[11] = work_group_scan_exclusive_min((long)v);\n"
"}\n";

int main(void)
{
        cl_platform_id plat; cl_device_id dev; cl_int err;
        CHECK(clGetPlatformIDs(1, &plat, NULL));
        CHECK(clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL));
        cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err); CHECK(err);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &err); CHECK(err);
        cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &err); CHECK(err);
        err = clBuildProgram(p, 1, &dev, "-cl-std=CL3.0", NULL, NULL);
        if (err) {
                char log[16384]; clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL);
                printf("BUILD LOG:\n%s\nFAIL build %d\n", log, err); return 1;
        }
        cl_kernel k = clCreateKernel(p, "wgf", &err); CHECK(err);
        static const size_t cases[][2] = {{256, 1}, {256, 16}, {256, 64}, {1024, 256}, {1000, 96}, {300, 200}, {37, 37}};
        long total = 0;
        for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; c++) {
                size_t G = cases[c][0], L = cases[c][1];
                int *in = malloc(G * 4);
                for (size_t i = 0; i < G; i++) in[i] = (int)((i * 2654435761u) % 201) - 100 + (i == 5 ? 177 - 100 : 0);
                cl_mem bi = clCreateBuffer(ctx, CL_MEM_COPY_HOST_PTR, G * 4, in, &err); CHECK(err);
                cl_mem bo = clCreateBuffer(ctx, 0, G * NF * 8, NULL, &err); CHECK(err);
                CHECK(clSetKernelArg(k, 0, sizeof bi, &bi));
                CHECK(clSetKernelArg(k, 1, sizeof bo, &bo));
                CHECK(clEnqueueNDRangeKernel(q, k, 1, NULL, &G, &L, 0, NULL, NULL));
                long long *o = malloc(G * NF * 8);
                CHECK(clEnqueueReadBuffer(q, bo, CL_TRUE, 0, G * NF * 8, o, 0, NULL, NULL));
                long bad = 0;
                for (size_t g0 = 0; g0 < G; g0 += L) {
                        size_t n = G - g0 < L ? G - g0 : L;
                        long long sum = 0, mn = 1LL << 40, lsum = 0, inc = 0, imax = -(1LL << 40), emin = 0x7fffffffffffffffLL; /* exclusive min identity is LONG_MAX */
                        unsigned umax = 0; float fsum = 0; int all = 1, any = 0;
                        for (size_t i = 0; i < n; i++) {
                                int v = in[g0 + i];
                                sum += v; if (v < mn) mn = v; if ((unsigned)v > umax) umax = v;
                                lsum += (long long)v * 1000000007LL; fsum += (float)(v & 15);
                                all &= v > -1000; any |= v == 77;
                        }
                        for (size_t i = 0; i < n; i++) {
                                int v = in[g0 + i];
                                long long *r = o + (g0 + i) * NF;
                                long long excl = inc; inc += v; if (v > imax) imax = v;
                                long long want[NF] = {sum, inc, excl, mn, (long long)umax, imax, lsum, (long long)fsum,
                                                      in[g0 + n / 2], all, any, emin};
                                if (n / 2 >= n) want[8] = r[8];
                                for (int f = 0; f < NF; f++)
                                        if (r[f] != want[f]) {
                                                if (bad < 4) printf("  case %u item %zu field %d got %lld want %lld\n", c, g0 + i, f, r[f], want[f]);
                                                bad++;
                                        }
                                if (v < emin) emin = v;
                        }
                }
                printf("case %u: global %zu local %zu: %ld bad\n", c, G, L, bad);
                total += bad;
                free(in); free(o); clReleaseMemObject(bi); clReleaseMemObject(bo);
        }
        printf("WGF wrong=%ld\n", total);
        return total != 0;
}

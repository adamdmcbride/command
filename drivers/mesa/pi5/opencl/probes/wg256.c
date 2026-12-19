// SPDX-License-Identifier: MIT
// wg256: regression probe for work-group sizes 65..256 (the CSD payload's local index split)
// and non-uniform groups. Each case launches a 1D or 2D range; every work-item writes its
// global id, local id, group id, local size and a barrier-checked local-memory value; the host
// checks all of them. Prints one line per case and "WG256 wrong=N".
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)

static const char *src =
"kernel void wg(global uint *out) {\n"
"  local uint sh[256];\n"
"  uint lid = get_local_linear_id();\n"
"  uint lsz = get_local_size(0) * get_local_size(1);\n"
"  sh[lid] = lid * 3u + 1u;\n"
"  barrier(CLK_LOCAL_MEM_FENCE);\n"
"  uint peer = sh[lsz - 1u - lid];\n"   /* written by another work-item before the barrier */
"  size_t gx = get_global_id(0), gy = get_global_id(1);\n"
"  size_t i = (gy * get_global_size(0) + gx) * 6;\n"
"  out[i+0] = gx | (gy << 16);\n"
"  out[i+1] = get_local_id(0) | (get_local_id(1) << 16);\n"
"  out[i+2] = get_group_id(0) | (get_group_id(1) << 16);\n"
"  out[i+3] = get_local_size(0) | (get_local_size(1) << 16);\n"
"  out[i+4] = peer;\n"
"  out[i+5] = get_enqueued_local_size(0) | (get_enqueued_local_size(1) << 16);\n"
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
        cl_kernel k = clCreateKernel(p, "wg", &err); CHECK(err);
        size_t kwg = 0;
        CHECK(clGetKernelWorkGroupInfo(k, dev, CL_KERNEL_WORK_GROUP_SIZE, sizeof kwg, &kwg, NULL));
        printf("WG256 kernel work-group size %zu\n", kwg);
        /* dims, gws x/y, lws x/y (0 = let the runtime choose) */
        static const int cases[][5] = {
                {1, 4096, 1, 64, 1}, {1, 4096, 1, 65, 1}, {1, 4096, 1, 96, 1}, {1, 4096, 1, 128, 1},
                {1, 4096, 1, 200, 1}, {1, 4096, 1, 256, 1}, {1, 1000, 1, 256, 1}, {1, 777, 1, 100, 1},
                {2, 64, 64, 16, 16}, {2, 50, 37, 16, 16}, {2, 300, 3, 128, 2}, {1, 65536, 1, 0, 1},
        };
        long total = 0;
        for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; c++) {
                int dims = cases[c][0];
                size_t g[2] = {cases[c][1], cases[c][2]}, l[2] = {cases[c][3], cases[c][4]};
                size_t n = g[0] * g[1];
                cl_mem buf = clCreateBuffer(ctx, CL_MEM_READ_WRITE, n * 24, NULL, &err); CHECK(err);
                CHECK(clSetKernelArg(k, 0, sizeof buf, &buf));
                if (l[0] && l[0] * l[1] > kwg) { printf("case %u: lws %zux%zu above kernel limit, skipped\n", c, l[0], l[1]); clReleaseMemObject(buf); continue; }
                CHECK(clEnqueueNDRangeKernel(q, k, dims, NULL, g, l[0] ? l : NULL, 0, NULL, NULL));
                cl_uint *h = malloc(n * 24);
                CHECK(clEnqueueReadBuffer(q, buf, CL_TRUE, 0, n * 24, h, 0, NULL, NULL));
                size_t lx = l[0], ly = l[1];
                if (!lx) { lx = (h[3] & 0xffff); ly = 1; }   /* runtime choice: read group 0 */
                long bad = 0;
                for (size_t y = 0; y < g[1]; y++)
                        for (size_t x = 0; x < g[0]; x++) {
                                cl_uint *o = h + (y * g[0] + x) * 6;
                                size_t gxi = x / lx, gyi = y / ly;
                                size_t sx = (gxi + 1) * lx <= g[0] ? lx : g[0] % lx;
                                size_t sy = (gyi + 1) * ly <= g[1] ? ly : g[1] % ly;
                                size_t lix = x % lx, liy = y % ly, lin = liy * sx + lix, lsz = sx * sy;
                                cl_uint want[6] = {(cl_uint)(x | (y << 16)), (cl_uint)(lix | (liy << 16)),
                                                   (cl_uint)(gxi | (gyi << 16)), (cl_uint)(sx | (sy << 16)),
                                                   (cl_uint)((lsz - 1 - lin) * 3 + 1), (cl_uint)(lx | (ly << 16))};
                                for (int f = 0; f < 6; f++)
                                        if (o[f] != want[f]) {
                                                if (bad < 3)
                                                        printf("  case %u x=%zu y=%zu field %d got %#x want %#x\n", c, x, y, f, o[f], want[f]);
                                                bad++;
                                        }
                        }
                printf("case %u: %dD global %zux%zu local %zux%zu: %ld bad\n", c, dims, g[0], g[1], lx, ly, bad);
                total += bad;
                free(h);
                clReleaseMemObject(buf);
        }
        printf("WG256 wrong=%ld\n", total);
        return total != 0;
}

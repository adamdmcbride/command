// SPDX-License-Identifier: MIT
// nu: non-uniform work-groups. A 2D launch with global {37,19}, local {8,4}, offset {3,5}
// (remainder groups 5x3) writes its work-item functions; the host checks every value.
// A CL1.2 build of the same kernel must refuse the launch (CL_INVALID_WORK_GROUP_SIZE).
// Prints "NU wrong=N uniform-rule=OK|BAD".
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)

static const char *src =
"kernel void nu(global uint *out) {\n"
"  size_t gx = get_global_id(0), gy = get_global_id(1);\n"
"  size_t i = ((gy - get_global_offset(1)) * get_global_size(0) + (gx - get_global_offset(0))) * 12;\n"
"  out[i+0] = gx; out[i+1] = gy;\n"
"  out[i+2] = get_local_size(0); out[i+3] = get_local_size(1);\n"
"  out[i+4] = get_enqueued_local_size(0); out[i+5] = get_enqueued_local_size(1);\n"
"  out[i+6] = get_group_id(0); out[i+7] = get_group_id(1);\n"
"  out[i+8] = get_num_groups(0) | (get_num_groups(1) << 16);\n"
"  out[i+9] = get_local_id(0) | (get_local_id(1) << 16);\n"
"  out[i+10] = get_global_linear_id();\n"
"  out[i+11] = get_local_linear_id();\n"
"}\n";

int main(void)
{
        cl_platform_id plat; cl_device_id dev; cl_int err;
        CHECK(clGetPlatformIDs(1, &plat, NULL));
        CHECK(clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL));
        cl_bool nus = 0;
        CHECK(clGetDeviceInfo(dev, CL_DEVICE_NON_UNIFORM_WORK_GROUP_SUPPORT, sizeof nus, &nus, NULL));
        printf("NU device support %d\n", nus);
        cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err); CHECK(err);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &err); CHECK(err);
        enum { GX = 37, GY = 19, LX = 8, LY = 4, OX = 3, OY = 5 };
        size_t gws[2] = {GX, GY}, lws[2] = {LX, LY}, off[2] = {OX, OY};
        cl_mem buf = clCreateBuffer(ctx, CL_MEM_READ_WRITE, GX * GY * 12 * 4, NULL, &err); CHECK(err);
        cl_uint *h = calloc(GX * GY * 12, 4);
        int wrong = 0;
        for (int pass = 0; pass < 2; pass++) {
                cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &err); CHECK(err);
                CHECK(clBuildProgram(p, 1, &dev, pass == 0 ? "-cl-std=CL3.0" : "", NULL, NULL));
                cl_kernel k = clCreateKernel(p, "nu", &err); CHECK(err);
                CHECK(clSetKernelArg(k, 0, sizeof buf, &buf));
                err = clEnqueueNDRangeKernel(q, k, 2, off, gws, lws, 0, NULL, NULL);
                if (pass == 1) {
                        printf("NU uniform-rule=%s (%d)\n", err == CL_INVALID_WORK_GROUP_SIZE ? "OK" : "BAD", err);
                        break;
                }
                CHECK(err);
                CHECK(clEnqueueReadBuffer(q, buf, CL_TRUE, 0, GX * GY * 12 * 4, h, 0, NULL, NULL));
        }
        const unsigned NGX = (GX + LX - 1) / LX, NGY = (GY + LY - 1) / LY;
        for (unsigned y = 0; y < GY; y++)
                for (unsigned x = 0; x < GX; x++) {
                        cl_uint *o = h + (y * GX + x) * 12;
                        unsigned grx = x / LX, gry = y / LY;
                        unsigned lsx = grx == GX / LX ? GX % LX : LX, lsy = gry == GY / LY ? GY % LY : LY;
                        unsigned lx = x % LX, ly = y % LY;
                        cl_uint want[12] = {x + OX, y + OY, lsx, lsy, LX, LY, grx, gry,
                                            NGX | (NGY << 16), lx | (ly << 16), y * GX + x, ly * lsx + lx};
                        for (int c = 0; c < 12; c++)
                                if (o[c] != want[c]) {
                                        if (wrong < 8)
                                                printf("x=%u y=%u field %d got %u want %u\n", x, y, c, o[c], want[c]);
                                        wrong++;
                                }
                }
        printf("NU wrong=%d\n", wrong);
        return wrong != 0;
}

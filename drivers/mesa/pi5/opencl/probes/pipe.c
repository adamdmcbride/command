// SPDX-License-Identifier: MIT
// pipe: OpenCL 2.x pipes on the GPU. A producer kernel writes G packets with
// write_pipe, reserve_write_pipe/write_pipe(rid) and work_group_reserve_write_pipe;
// a consumer kernel reads them back the same three ways. The host checks that
// every value came out exactly once and that a pipe full of packets refuses the
// next write. Prints "PIPE wrong=N" (0 = right).
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)

static const char *src =
"kernel void put(write_only pipe int p, global const int *src, int mode) {\n"
"  int i = get_global_id(0);\n"
"  if (mode == 0) { write_pipe(p, &src[i]); return; }\n"
"  if (mode == 1) {\n"
"    reserve_id_t r = reserve_write_pipe(p, 1);\n"
"    if (is_valid_reserve_id(r)) { write_pipe(p, r, 0, &src[i]); commit_write_pipe(p, r); }\n"
"    return;\n"
"  }\n"
"  reserve_id_t r = work_group_reserve_write_pipe(p, get_local_size(0));\n"
"  if (is_valid_reserve_id(r)) write_pipe(p, r, get_local_id(0), &src[i]);\n"
"  work_group_commit_write_pipe(p, r);\n"
"}\n"
"kernel void get(read_only pipe int p, global int *dst, int mode) {\n"
"  int i = get_global_id(0); int v = -1;\n"
"  if (mode == 0) { if (read_pipe(p, &v)) v = -2; dst[i] = v; return; }\n"
"  if (mode == 1) {\n"
"    reserve_id_t r = reserve_read_pipe(p, 1);\n"
"    if (is_valid_reserve_id(r)) { read_pipe(p, r, 0, &v); commit_read_pipe(p, r); } else v = -3;\n"
"    dst[i] = v; return;\n"
"  }\n"
"  reserve_id_t r = work_group_reserve_read_pipe(p, get_local_size(0));\n"
"  if (is_valid_reserve_id(r)) read_pipe(p, r, get_local_id(0), &v); else v = -4;\n"
"  work_group_commit_read_pipe(p, r);\n"
"  dst[i] = v;\n"
"}\n"
"kernel void info(read_only pipe int p, global uint *o) {\n"
"  o[0] = get_pipe_num_packets(p); o[1] = get_pipe_max_packets(p);\n"
"}\n";

int main(void)
{
        cl_platform_id plat; cl_device_id dev; cl_int err;
        CHECK(clGetPlatformIDs(1, &plat, NULL));
        CHECK(clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL));
        cl_bool sup = 0; cl_uint maxpk = 0;
        CHECK(clGetDeviceInfo(dev, CL_DEVICE_PIPE_SUPPORT, sizeof sup, &sup, NULL));
        CHECK(clGetDeviceInfo(dev, CL_DEVICE_PIPE_MAX_PACKET_SIZE, sizeof maxpk, &maxpk, NULL));
        printf("PIPE support %d max packet %u\n", sup, maxpk);
        if (!sup) return 1;
        cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err); CHECK(err);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &err); CHECK(err);
        cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &err); CHECK(err);
        err = clBuildProgram(p, 1, &dev, "-cl-std=CL3.0", NULL, NULL);
        if (err) {
                char log[8192]; clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL);
                printf("BUILD LOG:\n%s\nFAIL build %d\n", log, err); return 1;
        }
        cl_kernel kp = clCreateKernel(p, "put", &err); CHECK(err);
        cl_kernel kg = clCreateKernel(p, "get", &err); CHECK(err);
        cl_kernel ki = clCreateKernel(p, "info", &err); CHECK(err);

        enum { G = 4096, L = 32 };
        int *h = malloc(G * sizeof(int)), *o = malloc(G * sizeof(int));
        for (int i = 0; i < G; i++) h[i] = i * 7 + 3;
        cl_mem src_b = clCreateBuffer(ctx, CL_MEM_COPY_HOST_PTR, G * sizeof(int), h, &err); CHECK(err);
        cl_mem dst_b = clCreateBuffer(ctx, 0, G * sizeof(int), NULL, &err); CHECK(err);
        cl_mem inf_b = clCreateBuffer(ctx, 0, 8, NULL, &err); CHECK(err);
        cl_mem pp = clCreatePipe(ctx, 0, sizeof(int), G, NULL, &err); CHECK(err);
        cl_uint ps = 0, mp = 0;
        CHECK(clGetPipeInfo(pp, CL_PIPE_PACKET_SIZE, sizeof ps, &ps, NULL));
        CHECK(clGetPipeInfo(pp, CL_PIPE_MAX_PACKETS, sizeof mp, &mp, NULL));
        printf("PIPE info packet %u max %u\n", ps, mp);
        long wrong = 0;
        size_t g = G, l = L, one = 1;
        for (int mode = 0; mode < 3; mode++) {
                CHECK(clSetKernelArg(kp, 0, sizeof pp, &pp)); CHECK(clSetKernelArg(kp, 1, sizeof src_b, &src_b));
                CHECK(clSetKernelArg(kp, 2, sizeof mode, &mode));
                CHECK(clSetKernelArg(kg, 0, sizeof pp, &pp)); CHECK(clSetKernelArg(kg, 1, sizeof dst_b, &dst_b));
                CHECK(clSetKernelArg(kg, 2, sizeof mode, &mode));
                CHECK(clSetKernelArg(ki, 0, sizeof pp, &pp)); CHECK(clSetKernelArg(ki, 1, sizeof inf_b, &inf_b));
                CHECK(clEnqueueNDRangeKernel(q, kp, 1, NULL, &g, &l, 0, NULL, NULL));
                cl_uint info[2] = { 0, 0 };
                CHECK(clEnqueueNDRangeKernel(q, ki, 1, NULL, &one, &one, 0, NULL, NULL));
                CHECK(clEnqueueReadBuffer(q, inf_b, CL_TRUE, 0, 8, info, 0, NULL, NULL));
                /* the pipe is full: one more put of mode 0 must fail and leave it at G */
                if (mode == 0) {
                        CHECK(clEnqueueNDRangeKernel(q, kp, 1, NULL, &l, &l, 0, NULL, NULL));
                }
                CHECK(clEnqueueNDRangeKernel(q, kg, 1, NULL, &g, &l, 0, NULL, NULL));
                CHECK(clEnqueueReadBuffer(q, dst_b, CL_TRUE, 0, G * sizeof(int), o, 0, NULL, NULL));
                char *seen = calloc(G, 1); long bad = 0;
                for (int i = 0; i < G; i++) {
                        int v = o[i];
                        if (v < 3 || (v - 3) % 7 || (v - 3) / 7 >= G || seen[(v - 3) / 7]++) bad++;
                }
                free(seen);
                printf("PIPE mode %d: after put num=%u max=%u, %ld bad of %d (first %d %d %d)\n",
                       mode, info[0], info[1], bad, G, o[0], o[1], o[G - 1]);
                wrong += bad + (info[0] != G) + (info[1] != G);
        }
        printf("PIPE wrong=%ld\n", wrong);
        return wrong != 0;
}

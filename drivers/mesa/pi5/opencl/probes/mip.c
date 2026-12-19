// SPDX-License-Identifier: MIT
// mip: cl_khr_mipmap_image / cl_khr_mipmap_image_writes on one 2D CL_RGBA/CL_UNSIGNED_INT8 image,
// 16x16 with 4 levels. Checks: host write+read per level; map of level 2 (pitches and data);
// clFillImage and clCopyImage at a level; kernel read with sampler and explicit LOD; kernel
// write_imageui with LOD; get_image_num_mip_levels on read and write images. No barriers.
// Prints one line per check and "MIP ALL PASS" or "MIP FAILED".
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <CL/cl_ext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHK(x) do { cl_int e_ = (x); if (e_) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); bad++; } } while (0)
static int bad;
static const char *src =
"__kernel void rd(read_only image2d_t im, sampler_t s, __global uint4 *o, float lod, int w) {\n"
"  int x = get_global_id(0), y = get_global_id(1);\n"
"  float2 c = (float2)((x + 0.5f) / w, (y + 0.5f) / w);\n"
"  o[y * w + x] = read_imageui(im, s, c, lod);\n"
"}\n"
"#pragma OPENCL EXTENSION cl_khr_mipmap_image_writes : enable\n"
"__kernel void wr(write_only image2d_t im, int lod) {\n"
"  int x = get_global_id(0), y = get_global_id(1);\n"
"  write_imageui(im, (int2)(x, y), lod, (uint4)(200 + lod, x, y, 7));\n"
"}\n"
"__kernel void nl(read_only image2d_t a, write_only image2d_t b, __global int *o) {\n"
"  o[0] = get_image_num_mip_levels(a); o[1] = get_image_num_mip_levels(b);\n"
"  o[2] = get_image_width(a); o[3] = get_image_width(b);\n"
"}\n";

static unsigned char val(int l, int x, int y, int c) { return (unsigned char)(c == 0 ? 10 * l + 1 : c == 1 ? x : c == 2 ? y : 0x55); }

int main(void) {
    cl_platform_id p; cl_device_id d; cl_int e;
    CHK(clGetPlatformIDs(1, &p, NULL)); CHK(clGetDeviceIDs(p, CL_DEVICE_TYPE_GPU, 1, &d, NULL));
    char ext[8192] = ""; clGetDeviceInfo(d, CL_DEVICE_EXTENSIONS, sizeof ext, ext, NULL);
    printf("ext mipmap_image=%d mipmap_image_writes=%d\n", !!strstr(ext, "cl_khr_mipmap_image "), !!strstr(ext, "cl_khr_mipmap_image_writes"));
    cl_context ctx = clCreateContext(NULL, 1, &d, NULL, NULL, &e); CHK(e);
    cl_command_queue q = clCreateCommandQueueWithProperties(ctx, d, NULL, &e); CHK(e);
    const int W = 16, L = 4;
    cl_image_format f = {CL_RGBA, CL_UNSIGNED_INT8};
    cl_image_desc ds; memset(&ds, 0, sizeof ds);
    ds.image_type = CL_MEM_OBJECT_IMAGE2D; ds.image_width = W; ds.image_height = W; ds.num_mip_levels = L;
    cl_mem im = clCreateImage(ctx, CL_MEM_READ_WRITE, &f, &ds, NULL, &e); CHK(e);
    cl_mem im2 = clCreateImage(ctx, CL_MEM_READ_WRITE, &f, &ds, NULL, &e); CHK(e);
    cl_uint nl = 0; CHK(clGetImageInfo(im, CL_IMAGE_NUM_MIP_LEVELS, sizeof nl, &nl, NULL));
    printf("%s CL_IMAGE_NUM_MIP_LEVELS=%u\n", nl == (cl_uint)L ? "OK" : "BAD", nl); if (nl != (cl_uint)L) bad++;
    unsigned char *buf = malloc(W * W * 4), *rb = malloc(W * W * 4);
    // 1. host write + read per level
    int wrong = 0;
    for (int l = 0; l < L; l++) {
        int w = W >> l;
        for (int y = 0; y < w; y++) for (int x = 0; x < w; x++) for (int c = 0; c < 4; c++) buf[(y * w + x) * 4 + c] = val(l, x, y, c);
        size_t o[3] = {0, 0, (size_t)l}, r[3] = {(size_t)w, (size_t)w, 1};
        CHK(clEnqueueWriteImage(q, im, CL_TRUE, o, r, 0, 0, buf, 0, NULL, NULL));
    }
    for (int l = 0; l < L; l++) {
        int w = W >> l;
        size_t o[3] = {0, 0, (size_t)l}, r[3] = {(size_t)w, (size_t)w, 1};
        memset(rb, 0, W * W * 4);
        CHK(clEnqueueReadImage(q, im, CL_TRUE, o, r, 0, 0, rb, 0, NULL, NULL));
        for (int y = 0; y < w; y++) for (int x = 0; x < w; x++) for (int c = 0; c < 4; c++) wrong += rb[(y * w + x) * 4 + c] != val(l, x, y, c);
    }
    printf("%s host write/read 4 levels wrong=%d\n", wrong ? "BAD" : "OK", wrong); bad += !!wrong;
    // 2. map level 2
    {
        size_t o[3] = {0, 0, 2}, r[3] = {4, 4, 1}, rp = 0, sp = 0; wrong = 0;
        unsigned char *m = clEnqueueMapImage(q, im, CL_TRUE, CL_MAP_READ, o, r, &rp, &sp, 0, NULL, NULL, &e); CHK(e);
        if (m) {
            for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) for (int c = 0; c < 4; c++) wrong += m[y * rp + x * 4 + c] != val(2, x, y, c);
            CHK(clEnqueueUnmapMemObject(q, im, m, 0, NULL, NULL)); clFinish(q);
        }
        printf("%s map level 2 row_pitch=%zu wrong=%d\n", (wrong || !m || rp < 16) ? "BAD" : "OK", rp, wrong); bad += (wrong || !m || rp < 16);
    }
    // 3. fill level 1 of im2, copy level 3 of im to level 3 of im2, read both back
    {
        cl_uint4 col = {{9, 8, 7, 6}}; size_t o[3] = {0, 0, 1}, r[3] = {8, 8, 1}; wrong = 0;
        CHK(clEnqueueFillImage(q, im2, &col, o, r, 0, NULL, NULL));
        CHK(clEnqueueReadImage(q, im2, CL_TRUE, o, r, 0, 0, rb, 0, NULL, NULL));
        for (int i = 0; i < 64; i++) wrong += rb[i * 4] != 9 || rb[i * 4 + 3] != 6;
        size_t s3[3] = {0, 0, 3}, r3[3] = {2, 2, 1};
        CHK(clEnqueueCopyImage(q, im, im2, s3, s3, r3, 0, NULL, NULL));
        CHK(clEnqueueReadImage(q, im2, CL_TRUE, s3, r3, 0, 0, rb, 0, NULL, NULL));
        for (int y = 0; y < 2; y++) for (int x = 0; x < 2; x++) for (int c = 0; c < 4; c++) wrong += rb[(y * 2 + x) * 4 + c] != val(3, x, y, c);
        printf("%s fill level 1 + copy level 3 wrong=%d\n", wrong ? "BAD" : "OK", wrong); bad += !!wrong;
    }
    cl_program pr = clCreateProgramWithSource(ctx, 1, &src, NULL, &e); CHK(e);
    if (clBuildProgram(pr, 1, &d, "-cl-std=CL3.0", NULL, NULL)) {
        char log[16384] = ""; clGetProgramBuildInfo(pr, d, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL);
        printf("FAIL build: %s\n", log); printf("MIP FAILED\n"); return 1;
    }
    cl_mem ob = clCreateBuffer(ctx, CL_MEM_READ_WRITE, W * W * 16, NULL, &e); CHK(e);
    // 4. kernel read with sampler + explicit LOD, each level
    {
        cl_sampler_properties sp[] = {CL_SAMPLER_NORMALIZED_COORDS, CL_TRUE, CL_SAMPLER_ADDRESSING_MODE, CL_ADDRESS_CLAMP_TO_EDGE,
                                      CL_SAMPLER_FILTER_MODE, CL_FILTER_NEAREST, CL_SAMPLER_MIP_FILTER_MODE_KHR, CL_FILTER_NEAREST, 0};
        cl_sampler s = clCreateSamplerWithProperties(ctx, sp, &e); CHK(e);
        cl_kernel k = clCreateKernel(pr, "rd", &e); CHK(e);
        for (int l = 0; l < L; l++) {
            int w = W >> l; float lod = (float)l; wrong = 0;
            CHK(clSetKernelArg(k, 0, sizeof im, &im)); CHK(clSetKernelArg(k, 1, sizeof s, &s)); CHK(clSetKernelArg(k, 2, sizeof ob, &ob));
            CHK(clSetKernelArg(k, 3, sizeof lod, &lod)); CHK(clSetKernelArg(k, 4, sizeof w, &w));
            size_t g[2] = {(size_t)w, (size_t)w};
            CHK(clEnqueueNDRangeKernel(q, k, 2, NULL, g, NULL, 0, NULL, NULL));
            cl_uint res[W * W * 4]; CHK(clEnqueueReadBuffer(q, ob, CL_TRUE, 0, w * w * 16, res, 0, NULL, NULL));
            for (int y = 0; y < w; y++) for (int x = 0; x < w; x++) for (int c = 0; c < 4; c++) wrong += res[(y * w + x) * 4 + c] != val(l, x, y, c);
            printf("%s kernel read lod=%d wrong=%d (first %u,%u,%u,%u)\n", wrong ? "BAD" : "OK", l, wrong, res[0], res[1], res[2], res[3]); bad += !!wrong;
        }
    }
    // 5. kernel write with LOD into im2 levels 0..3, host read back
    {
        cl_kernel k = clCreateKernel(pr, "wr", &e); CHK(e);
        for (int l = 0; l < L; l++) {
            int w = W >> l; wrong = 0;
            CHK(clSetKernelArg(k, 0, sizeof im2, &im2)); CHK(clSetKernelArg(k, 1, sizeof l, &l));
            size_t g[2] = {(size_t)w, (size_t)w};
            CHK(clEnqueueNDRangeKernel(q, k, 2, NULL, g, NULL, 0, NULL, NULL));
            size_t o[3] = {0, 0, (size_t)l}, r[3] = {(size_t)w, (size_t)w, 1};
            CHK(clEnqueueReadImage(q, im2, CL_TRUE, o, r, 0, 0, rb, 0, NULL, NULL));
            for (int y = 0; y < w; y++) for (int x = 0; x < w; x++) {
                unsigned char *t = rb + (y * w + x) * 4;
                wrong += t[0] != 200 + l || t[1] != x || t[2] != y || t[3] != 7;
            }
            printf("%s kernel write lod=%d wrong=%d (first %u,%u,%u,%u)\n", wrong ? "BAD" : "OK", l, wrong, rb[0], rb[1], rb[2], rb[3]); bad += !!wrong;
        }
    }
    // 6. get_image_num_mip_levels
    {
        cl_kernel k = clCreateKernel(pr, "nl", &e); CHK(e);
        CHK(clSetKernelArg(k, 0, sizeof im, &im)); CHK(clSetKernelArg(k, 1, sizeof im2, &im2)); CHK(clSetKernelArg(k, 2, sizeof ob, &ob));
        size_t g = 1; CHK(clEnqueueNDRangeKernel(q, k, 1, NULL, &g, NULL, 0, NULL, NULL));
        cl_int r[4]; CHK(clEnqueueReadBuffer(q, ob, CL_TRUE, 0, sizeof r, r, 0, NULL, NULL));
        int ok = r[0] == L && r[1] == L && r[2] == W && r[3] == W;
        printf("%s get_image_num_mip_levels read=%d write=%d width=%d,%d\n", ok ? "OK" : "BAD", r[0], r[1], r[2], r[3]); bad += !ok;
    }
    printf(bad ? "MIP FAILED\n" : "MIP ALL PASS\n");
    return bad != 0;
}

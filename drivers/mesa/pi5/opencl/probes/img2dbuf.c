// SPDX-License-Identifier: MIT
// img2dbuf: cl_khr_image2d_from_buffer on the GPU. A 2D RGBA8 image over a buffer with a
// padded row pitch (and one with pitch == width): a kernel reads it with a sampler
// (normalized coordinates, nearest) and without one, another writes it with write_imageui,
// and the host checks the buffer bytes, padding untouched. Prints "IMG2DBUF wrong=N".
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)

static const char *src =
"constant sampler_t sn = CLK_NORMALIZED_COORDS_TRUE | CLK_ADDRESS_CLAMP_TO_EDGE | CLK_FILTER_NEAREST;\n"
"kernel void rd(read_only image2d_t img, global uint4 *o, global uint4 *o2) {\n"
"  int x = get_global_id(0), y = get_global_id(1), w = get_image_width(img), h = get_image_height(img);\n"
"  float2 c = (float2)((x + 0.5f) / w, (y + 0.5f) / h);\n"
"  o[y * w + x] = read_imageui(img, sn, c);\n"
"  o2[y * w + x] = read_imageui(img, (int2)(x, y));\n"
"}\n"
"kernel void wr(write_only image2d_t img) {\n"
"  int x = get_global_id(0), y = get_global_id(1);\n"
"  write_imageui(img, (int2)(x, y), (uint4)(x & 255, y & 255, (x ^ y) & 255, 200));\n"
"}\n"
"kernel void dims(read_only image2d_t img, global int *o) { o[0] = get_image_width(img); o[1] = get_image_height(img); }\n";

static long run(cl_context ctx, cl_command_queue q, cl_program p, int W, int H, int P)
{
        cl_int err; long wrong = 0;
        unsigned char *h = malloc((size_t)P * H * 4), *back = malloc((size_t)P * H * 4);
        for (int i = 0; i < P * H * 4; i++) h[i] = (unsigned char)(i * 13 + 7);
        cl_mem buf = clCreateBuffer(ctx, CL_MEM_COPY_HOST_PTR, (size_t)P * H * 4, h, &err); CHECK(err);
        cl_image_format fmt = { CL_RGBA, CL_UNSIGNED_INT8 };
        cl_image_desc d; memset(&d, 0, sizeof d);
        d.image_type = CL_MEM_OBJECT_IMAGE2D; d.image_width = W; d.image_height = H;
        d.image_row_pitch = (size_t)P * 4; d.mem_object = buf;
        cl_mem img = clCreateImage(ctx, CL_MEM_READ_WRITE, &fmt, &d, NULL, &err); CHECK(err);
        cl_mem o = clCreateBuffer(ctx, 0, (size_t)W * H * 16, NULL, &err); CHECK(err);
        cl_mem o2 = clCreateBuffer(ctx, 0, (size_t)W * H * 16, NULL, &err); CHECK(err);
        cl_mem od = clCreateBuffer(ctx, 0, 8, NULL, &err); CHECK(err);
        cl_kernel kr = clCreateKernel(p, "rd", &err); CHECK(err);
        cl_kernel kw = clCreateKernel(p, "wr", &err); CHECK(err);
        cl_kernel kd = clCreateKernel(p, "dims", &err); CHECK(err);
        size_t g[2] = { W, H }, one = 1;
        CHECK(clSetKernelArg(kd, 0, sizeof img, &img)); CHECK(clSetKernelArg(kd, 1, sizeof od, &od));
        CHECK(clEnqueueNDRangeKernel(q, kd, 1, NULL, &one, &one, 0, NULL, NULL));
        int dims[2]; CHECK(clEnqueueReadBuffer(q, od, CL_TRUE, 0, 8, dims, 0, NULL, NULL));
        if (dims[0] != W || dims[1] != H) wrong++;
        CHECK(clSetKernelArg(kr, 0, sizeof img, &img)); CHECK(clSetKernelArg(kr, 1, sizeof o, &o));
        CHECK(clSetKernelArg(kr, 2, sizeof o2, &o2));
        CHECK(clEnqueueNDRangeKernel(q, kr, 2, NULL, g, NULL, 0, NULL, NULL));
        unsigned *r = malloc((size_t)W * H * 16), *r2 = malloc((size_t)W * H * 16);
        CHECK(clEnqueueReadBuffer(q, o, CL_TRUE, 0, (size_t)W * H * 16, r, 0, NULL, NULL));
        CHECK(clEnqueueReadBuffer(q, o2, CL_TRUE, 0, (size_t)W * H * 16, r2, 0, NULL, NULL));
        long rbad = 0, r2bad = 0;
        for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++)
                        for (int c = 0; c < 4; c++) {
                                unsigned e = h[((size_t)y * P + x) * 4 + c];
                                rbad += r[((size_t)y * W + x) * 4 + c] != e;
                                r2bad += r2[((size_t)y * W + x) * 4 + c] != e;
                        }
        CHECK(clSetKernelArg(kw, 0, sizeof img, &img));
        CHECK(clEnqueueNDRangeKernel(q, kw, 2, NULL, g, NULL, 0, NULL, NULL));
        CHECK(clEnqueueReadBuffer(q, buf, CL_TRUE, 0, (size_t)P * H * 4, back, 0, NULL, NULL));
        long wbad = 0, padbad = 0;
        for (int y = 0; y < H; y++)
                for (int x = 0; x < P; x++)
                        for (int c = 0; c < 4; c++) {
                                size_t i = ((size_t)y * P + x) * 4 + c;
                                if (x < W) {
                                        unsigned v[4] = { x & 255, y & 255, (x ^ y) & 255, 200 };
                                        wbad += back[i] != v[c];
                                } else padbad += back[i] != h[i];
                        }
        printf("IMG2DBUF %dx%d pitch %d px: dims %dx%d, sampler read %ld bad, read %ld bad, write %ld bad, padding %ld changed (first %u,%u,%u,%u)\n",
               W, H, P, dims[0], dims[1], rbad, r2bad, wbad, padbad, r[0], r[1], r[2], r[3]);
        wrong += rbad + r2bad + wbad + padbad;
        clReleaseMemObject(img); clReleaseMemObject(buf); clReleaseMemObject(o); clReleaseMemObject(o2);
        free(h); free(back); free(r); free(r2);
        return wrong;
}

int main(void)
{
        cl_platform_id plat; cl_device_id dev; cl_int err;
        CHECK(clGetPlatformIDs(1, &plat, NULL));
        CHECK(clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL));
        cl_uint pa = 0, ba = 0;
        CHECK(clGetDeviceInfo(dev, CL_DEVICE_IMAGE_PITCH_ALIGNMENT, sizeof pa, &pa, NULL));
        CHECK(clGetDeviceInfo(dev, CL_DEVICE_IMAGE_BASE_ADDRESS_ALIGNMENT, sizeof ba, &ba, NULL));
        printf("IMG2DBUF pitch alignment %u base alignment %u\n", pa, ba);
        if (!pa) return 1;
        cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err); CHECK(err);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &err); CHECK(err);
        cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &err); CHECK(err);
        err = clBuildProgram(p, 1, &dev, "-cl-std=CL3.0", NULL, NULL);
        if (err) {
                char log[8192]; clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL);
                printf("BUILD LOG:\n%s\nFAIL build %d\n", log, err); return 1;
        }
        long wrong = run(ctx, q, p, 100, 37, 128) + run(ctx, q, p, 64, 64, 64) + run(ctx, q, p, 33, 5, 48);
        printf("IMG2DBUF wrong=%ld\n", wrong);
        return wrong != 0;
}

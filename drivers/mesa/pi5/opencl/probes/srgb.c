// SPDX-License-Identifier: MIT
// srgb: cl_khr_srgb_image_writes on the GPU. A kernel writes linear values to a CL_sRGBA
// UNORM_INT8 image; the host reads the raw bytes, which must be sRGB-encoded (alpha linear).
// Prints "SRGB wrong=N" (0 = right).
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)

static const char *src =
"kernel void rd(read_only image2d_t img, global float4 *out) {\n"
"  int x = get_global_id(0);\n"
"  out[x] = read_imagef(img, (int2)(x, 0));\n"
"}\n"
"kernel void wr(write_only image2d_t img) {\n"
"  int x = get_global_id(0);\n"
"  float v = x / 255.0f;\n"
"  write_imagef(img, (int2)(x, 0), (float4)(v, 1.0f - v, 0.5f, v));\n"
"}\n";

static double enc(double l)
{
        return l <= 0.0031308 ? l * 12.92 : 1.055 * pow(l, 1 / 2.4) - 0.055;
}

int main(void)
{
        cl_platform_id plat; cl_device_id dev; cl_int err;
        CHECK(clGetPlatformIDs(1, &plat, NULL));
        CHECK(clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL));
        char ext[16384] = "";
        CHECK(clGetDeviceInfo(dev, CL_DEVICE_EXTENSIONS, sizeof ext, ext, NULL));
        printf("SRGB extension %d\n", strstr(ext, "cl_khr_srgb_image_writes") != NULL);
        cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err); CHECK(err);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &err); CHECK(err);
        cl_image_format fmt = {CL_sRGBA, CL_UNORM_INT8};
        cl_image_desc d = {0}; d.image_type = CL_MEM_OBJECT_IMAGE2D; d.image_width = 256; d.image_height = 1;
        cl_mem img = clCreateImage(ctx, CL_MEM_WRITE_ONLY, &fmt, &d, NULL, &err); CHECK(err);
        cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &err); CHECK(err);
        err = clBuildProgram(p, 1, &dev, "-cl-std=CL3.0", NULL, NULL);
        if (err) {
                char log[8192]; clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL);
                printf("BUILD LOG:\n%s\nFAIL build %d\n", log, err); return 1;
        }
        /* 1: host bytes in, host bytes out (transfers only) */
        unsigned char in[256 * 4], px[256 * 4];
        size_t o[3] = {0, 0, 0}, r[3] = {256, 1, 1};
        for (int i = 0; i < 256 * 4; i++) in[i] = (unsigned char)(i * 7);
        cl_mem img2 = clCreateImage(ctx, CL_MEM_READ_ONLY, &fmt, &d, NULL, &err); CHECK(err);
        CHECK(clEnqueueWriteImage(q, img2, CL_TRUE, o, r, 0, 0, in, 0, NULL, NULL));
        CHECK(clEnqueueReadImage(q, img2, CL_TRUE, o, r, 0, 0, px, 0, NULL, NULL));
        int tw = 0;
        for (int i = 0; i < 256 * 4; i++) tw += px[i] != in[i];
        printf("SRGB transfer wrong=%d\n", tw);
        /* 2: kernel read of host sRGB bytes must decode to linear */
        cl_kernel kr = clCreateKernel(p, "rd", &err); CHECK(err);
        cl_mem fb = clCreateBuffer(ctx, CL_MEM_WRITE_ONLY, 256 * 16, NULL, &err); CHECK(err);
        CHECK(clSetKernelArg(kr, 0, sizeof img2, &img2));
        CHECK(clSetKernelArg(kr, 1, sizeof fb, &fb));
        size_t g0 = 256;
        CHECK(clEnqueueNDRangeKernel(q, kr, 1, NULL, &g0, NULL, 0, NULL, NULL));
        float f[256 * 4];
        CHECK(clEnqueueReadBuffer(q, fb, CL_TRUE, 0, sizeof f, f, 0, NULL, NULL));
        int rw = 0;
        for (int x = 0; x < 256; x++) for (int c = 0; c < 4; c++) {
                double b = in[x * 4 + c] / 255.0;
                double want = c == 3 ? b : (b <= 0.04045 ? b / 12.92 : pow((b + 0.055) / 1.055, 2.4));
                if (fabs(f[x * 4 + c] - want) > 0.002) { if (rw < 3) printf("rd x=%d c=%d got %f want %f\n", x, c, f[x*4+c], want); rw++; }
        }
        printf("SRGB read wrong=%d\n", rw);
        cl_kernel k = clCreateKernel(p, "wr", &err); CHECK(err);
        CHECK(clSetKernelArg(k, 0, sizeof img, &img));
        size_t g = 256;
        CHECK(clEnqueueNDRangeKernel(q, k, 1, NULL, &g, NULL, 0, NULL, NULL));
        CHECK(clEnqueueReadImage(q, img, CL_TRUE, o, r, 0, 0, px, 0, NULL, NULL));
        int wrong = 0;
        for (int x = 0; x < 256; x++) {
                double v = x / 255.0;
                int want[4] = {(int)lround(enc(v) * 255), (int)lround(enc(1 - v) * 255),
                               (int)lround(enc(0.5) * 255), x};
                for (int c = 0; c < 4; c++)
                        if (abs(px[x * 4 + c] - want[c]) > 1) {
                                if (wrong < 4)
                                        printf("x=%d c=%d got %d want %d\n", x, c, px[x * 4 + c], want[c]);
                                wrong++;
                        }
        }
        printf("SRGB px[128] %d %d %d %d\n", px[512], px[513], px[514], px[515]);
        printf("SRGB wrong=%d\n", wrong);
        return wrong != 0;
}

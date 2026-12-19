// SPDX-License-Identifier: MIT
// imgw: kernel image writes and reads for 8-bit 4-channel orders: CL_RGBA, CL_BGRA, CL_sRGBA,
// CL_sBGRA (UNORM_INT8). A kernel writes known linear values; the host checks the raw bytes;
// a second kernel reads the image back with read_imagef. Prints "IMGW wrong=N".
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)
static const char *src =
"kernel void wr(write_only image2d_t img) {\n"
"  int x = get_global_id(0);\n"
"  float v = x / 255.0f;\n"
"  write_imagef(img, (int2)(x, 0), (float4)(v, 1.0f - v, 0.25f, 0.75f));\n"
"}\n"
"kernel void rd(read_only image2d_t img, global float4 *out) {\n"
"  int x = get_global_id(0);\n"
"  out[x] = read_imagef(img, (int2)(x, 0));\n"
"}\n";
static double enc(double l) { return l <= 0.0031308 ? l * 12.92 : 1.055 * pow(l, 1 / 2.4) - 0.055; }
int main(void)
{
        cl_platform_id plat; cl_device_id dev; cl_int err;
        CHECK(clGetPlatformIDs(1, &plat, NULL));
        CHECK(clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL));
        cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err); CHECK(err);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &err); CHECK(err);
        cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &err); CHECK(err);
        CHECK(clBuildProgram(p, 1, &dev, "-cl-std=CL3.0", NULL, NULL));
        cl_kernel kw = clCreateKernel(p, "wr", &err); CHECK(err);
        cl_kernel kr = clCreateKernel(p, "rd", &err); CHECK(err);
        static const struct { cl_channel_order o; const char *n; int bgra, srgb; } orders[] = {
                {CL_RGBA, "RGBA", 0, 0}, {CL_BGRA, "BGRA", 1, 0}, {CL_sRGBA, "sRGBA", 0, 1}, {CL_sBGRA, "sBGRA", 1, 1}};
        int total = 0;
        for (unsigned t = 0; t < 4; t++) {
                cl_image_format fmt = {orders[t].o, CL_UNORM_INT8};
                cl_uint n = 0;
                cl_image_format fl[256];
                CHECK(clGetSupportedImageFormats(ctx, CL_MEM_WRITE_ONLY, CL_MEM_OBJECT_IMAGE2D, 256, fl, &n));
                int listed = 0;
                for (cl_uint i = 0; i < n; i++) listed |= fl[i].image_channel_order == fmt.image_channel_order && fl[i].image_channel_data_type == CL_UNORM_INT8;
                if (!listed) { printf("%s: not a write format, skipped\n", orders[t].n); continue; }
                cl_image_desc d = {0}; d.image_type = CL_MEM_OBJECT_IMAGE2D; d.image_width = 256; d.image_height = 1;
                cl_uint nrw = 0; int rwok = 0;
                CHECK(clGetSupportedImageFormats(ctx, CL_MEM_READ_WRITE, CL_MEM_OBJECT_IMAGE2D, 256, fl, &nrw));
                for (cl_uint i = 0; i < nrw; i++) rwok |= fl[i].image_channel_order == fmt.image_channel_order && fl[i].image_channel_data_type == CL_UNORM_INT8;
                cl_mem img = clCreateImage(ctx, rwok ? CL_MEM_READ_WRITE : CL_MEM_WRITE_ONLY, &fmt, &d, NULL, &err); CHECK(err);
                CHECK(clSetKernelArg(kw, 0, sizeof img, &img));
                size_t g = 256, o[3] = {0, 0, 0}, r[3] = {256, 1, 1};
                CHECK(clEnqueueNDRangeKernel(q, kw, 1, NULL, &g, NULL, 0, NULL, NULL));
                unsigned char px[1024];
                CHECK(clEnqueueReadImage(q, img, CL_TRUE, o, r, 0, 0, px, 0, NULL, NULL));
                int wrong = 0, rwrong = 0;
                for (int x = 0; x < 256; x++) {
                        double lin[4] = {x / 255.0, 1 - x / 255.0, 0.25, 0.75};
                        int want[4];
                        for (int c = 0; c < 4; c++) want[c] = (int)lround((orders[t].srgb && c < 3 ? enc(lin[c]) : lin[c]) * 255);
                        int mem[4];
                        for (int c = 0; c < 4; c++) mem[c] = want[c];
                        if (orders[t].bgra) { mem[0] = want[2]; mem[2] = want[0]; }
                        for (int c = 0; c < 4; c++)
                                if (abs(px[x * 4 + c] - mem[c]) > 1) { if (wrong < 3) printf("  %s x=%d byte %d got %d want %d\n", orders[t].n, x, c, px[x*4+c], mem[c]); wrong++; }
                }
                if (!rwok) { printf("%s: write wrong=%d (write-only format, read skipped)\n", orders[t].n, wrong); total += wrong; clReleaseMemObject(img); continue; }
                cl_mem fb = clCreateBuffer(ctx, CL_MEM_WRITE_ONLY, 256 * 16, NULL, &err); CHECK(err);
                CHECK(clSetKernelArg(kr, 0, sizeof img, &img));
                CHECK(clSetKernelArg(kr, 1, sizeof fb, &fb));
                CHECK(clEnqueueNDRangeKernel(q, kr, 1, NULL, &g, NULL, 0, NULL, NULL));
                float f[1024];
                CHECK(clEnqueueReadBuffer(q, fb, CL_TRUE, 0, sizeof f, f, 0, NULL, NULL));
                for (int x = 0; x < 256; x++) {
                        double lin[4] = {x / 255.0, 1 - x / 255.0, 0.25, 0.75};
                        for (int c = 0; c < 4; c++)
                                if (fabs(f[x * 4 + c] - lin[c]) > 0.01) { if (rwrong < 3) printf("  %s read x=%d c=%d got %f want %f\n", orders[t].n, x, c, f[x*4+c], lin[c]); rwrong++; }
                }
                printf("%s: write wrong=%d read wrong=%d\n", orders[t].n, wrong, rwrong);
                total += wrong + rwrong;
                clReleaseMemObject(fb); clReleaseMemObject(img);
        }
        printf("IMGW wrong=%d\n", total);
        return 0;
}

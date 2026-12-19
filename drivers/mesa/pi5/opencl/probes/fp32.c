// SPDX-License-Identifier: MIT
// fp32: how the device treats single-precision subnormals. For each operation, compares the
// device result bit for bit with the host (aarch64, subnormals preserved), and with the
// host result computed with inputs and output flushed to zero. Prints per op:
//   OP name exact=N flushed_only=N ulps1=N other=N   (of inputs that involve subnormals)
// "exact" everywhere means the device preserves subnormals (CL_FP_DENORM may be reported).
//   fp32 [-n N] [-o "build options"]
#include <CL/cl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)

static const char *src =
"kernel void ops(global const float *a, global const float *b, global const float *c, global uint *o, uint n) {\n"
"  uint i = get_global_id(0); if (i >= n) return;\n"
"  float x = a[i], y = b[i], z = c[i]; global uint *r = o + i * 8;\n"
"  r[0] = as_uint(x + y); r[1] = as_uint(x * y); r[2] = as_uint(fma(x, y, z)); r[3] = as_uint(x - y);\n"
"  r[4] = as_uint(x * 1.0f); r[5] = as_uint(fmin(x, y)); r[6] = as_uint(x / y); r[7] = as_uint(sqrt(x));\n"
"}\n";

static uint64_t rng = 0x243f6a8885a308d3ull;
static uint32_t next(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)rng; }
static float fb(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static uint32_t ub(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float ftz(float f) { return (fpclassify(f) == FP_SUBNORMAL) ? copysignf(0.0f, f) : f; }

int main(int argc, char **argv)
{
        unsigned n = 1 << 16; const char *opts = "";
        for (int i = 1; i < argc; i++) {
                if (!strcmp(argv[i], "-n") && i + 1 < argc) n = strtoul(argv[++i], 0, 0);
                else if (!strcmp(argv[i], "-o") && i + 1 < argc) opts = argv[++i];
        }
        cl_platform_id plat; cl_device_id dev; cl_int err;
        CHECK(clGetPlatformIDs(1, &plat, NULL));
        CHECK(clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL));
        cl_device_fp_config cfg = 0; clGetDeviceInfo(dev, CL_DEVICE_SINGLE_FP_CONFIG, sizeof cfg, &cfg, NULL);
        printf("SINGLE_FP_CONFIG 0x%llx\n", (unsigned long long)cfg);
        cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err); CHECK(err);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &err); CHECK(err);
        cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &err); CHECK(err);
        err = clBuildProgram(p, 1, &dev, opts, NULL, NULL);
        if (err) { printf("BUILD FAIL %d\n", err); return 1; }
        float *a = malloc(n * 4), *b = malloc(n * 4), *c = malloc(n * 4);
        for (unsigned i = 0; i < n; i++) {
                /* at least one subnormal operand or subnormal result */
                a[i] = fb((next() & 0x807fffff) | (i & 1 ? 0 : (next() % 3) << 23));
                b[i] = i % 3 == 0 ? fb((next() & 0x807fffff)) : fb(0x3f000000 | (next() & 0x807fffff));
                c[i] = fb(next() & 0x80ffffff);
        }
        cl_mem ma = clCreateBuffer(ctx, CL_MEM_COPY_HOST_PTR, n * 4, a, &err); CHECK(err);
        cl_mem mb = clCreateBuffer(ctx, CL_MEM_COPY_HOST_PTR, n * 4, b, &err); CHECK(err);
        cl_mem mc = clCreateBuffer(ctx, CL_MEM_COPY_HOST_PTR, n * 4, c, &err); CHECK(err);
        cl_mem mo = clCreateBuffer(ctx, CL_MEM_READ_WRITE, (size_t)n * 32, NULL, &err); CHECK(err);
        cl_kernel k = clCreateKernel(p, "ops", &err); CHECK(err);
        CHECK(clSetKernelArg(k, 0, sizeof ma, &ma)); CHECK(clSetKernelArg(k, 1, sizeof mb, &mb));
        CHECK(clSetKernelArg(k, 2, sizeof mc, &mc)); CHECK(clSetKernelArg(k, 3, sizeof mo, &mo));
        CHECK(clSetKernelArg(k, 4, 4, &n));
        size_t gs = (n + 63) / 64 * 64;
        CHECK(clEnqueueNDRangeKernel(q, k, 1, NULL, &gs, NULL, 0, NULL, NULL));
        uint32_t *o = malloc((size_t)n * 32);
        CHECK(clEnqueueReadBuffer(q, mo, CL_TRUE, 0, (size_t)n * 32, o, 0, NULL, NULL));
        static const char *names[8] = { "add", "mul", "fma", "sub", "mul1", "fmin", "div", "sqrt" };
        unsigned exact[8] = {0}, flushed[8] = {0}, ulp1[8] = {0}, other[8] = {0};
        for (unsigned i = 0; i < n; i++) {
                float x = a[i], y = b[i], z = c[i], fx = ftz(x), fy = ftz(y), fz = ftz(z);
                float e[8] = { x + y, x * y, fmaf(x, y, z), x - y, x * 1.0f, fminf(x, y), x / y, sqrtf(x) };
                float f[8] = { ftz(fx + fy), ftz(fx * fy), ftz(fmaf(fx, fy, fz)), ftz(fx - fy), ftz(fx * 1.0f),
                               ftz(fminf(fx, fy)), ftz(fx / fy), ftz(sqrtf(fx)) };
                for (int j = 0; j < 8; j++) {
                        uint32_t g = o[i * 8 + j];
                        if (isnan(fb(g)) && isnan(e[j])) { exact[j]++; continue; }
                        if (g == ub(e[j])) exact[j]++;
                        else if (g == ub(f[j]) || (isnan(fb(g)) && isnan(f[j]))) flushed[j]++;
                        else if (llabs((long long)g - (long long)ub(e[j])) <= 1) ulp1[j]++;
                        else other[j]++;
                }
        }
        for (int j = 0; j < 8; j++)
                printf("OP %-5s exact=%u flushed_only=%u ulps1=%u other=%u\n", names[j], exact[j], flushed[j], ulp1[j], other[j]);
        return 0;
}

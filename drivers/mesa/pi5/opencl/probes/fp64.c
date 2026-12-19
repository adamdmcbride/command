// SPDX-License-Identifier: MIT
// fp64: checks OpenCL double arithmetic on the device bit for bit against the host CPU
// (aarch64, IEEE binary64 in hardware; C99 fma/sqrt are correctly rounded). Inputs mix random
// bit patterns (NaN, inf, subnormals), random normal values, cancellation pairs and specials.
// Prints one line per operation: "OP name wrong=N of M" and, with -v, the first mismatches.
// Then times a dependent chain of fma/add/mul/div per work-item: "TIME op ns_per_op".
//   fp64 [-n N] [-v] [-t]
#include <CL/cl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)

static const char *src =
"#pragma OPENCL EXTENSION cl_khr_fp64 : enable\n"
"kernel void ops(global const double *a, global const double *b, global const double *c, global ulong *o, uint n) {\n"
"  uint i = get_global_id(0); if (i >= n) return;\n"
"  double x = a[i], y = b[i], z = c[i]; global ulong *r = o + (ulong)i * 24;\n"
"  r[0] = as_ulong(x + y); r[1] = as_ulong(x - y); r[2] = as_ulong(x * y); r[3] = as_ulong(x / y);\n"
"  r[4] = as_ulong(fma(x, y, z)); r[5] = as_ulong(sqrt(x)); r[6] = as_ulong(1.0 / x);\n"
"  r[7] = as_ulong((double)as_int((uint)as_ulong(y))); r[8] = as_ulong((double)as_uint((uint)as_ulong(y)));\n"
"  r[9] = as_ulong((double)as_long(as_ulong(y))); r[10] = as_ulong((double)as_ulong(z));\n"
"  r[11] = as_ulong((double)as_float((uint)as_ulong(z))); r[12] = (ulong)as_uint((float)x);\n"
"  r[13] = (ulong)(long)convert_int_sat(x); r[14] = (ulong)convert_long_sat(x);\n"
"  r[15] = (x < y) | ((x == y) << 1) | ((x <= y) << 2) | ((x != y) << 3) | (isnan(x) << 4) | (isinf(x) << 5);\n"
"  r[16] = as_ulong(floor(x)); r[17] = as_ulong(ceil(x)); r[18] = as_ulong(trunc(x)); r[19] = as_ulong(rint(x));\n"
"  r[20] = as_ulong(fmin(x, y)); r[21] = as_ulong(fmax(x, y)); r[22] = as_ulong(fabs(x)); r[23] = as_ulong(copysign(x, y));\n"
"}\n"
"kernel void chain_fma(global double *o, int k) { double v = get_global_id(0) * 1e-3, s = 1.0000001; for (int j = 0; j < k; j++) v = fma(v, s, 1e-9); o[get_global_id(0)] = v; }\n"
"kernel void chain_add(global double *o, int k) { double v = get_global_id(0) * 1e-3; for (int j = 0; j < k; j++) v = v + 1.0000001; o[get_global_id(0)] = v; }\n"
"kernel void chain_mul(global double *o, int k) { double v = get_global_id(0) * 1e-3 + 1; for (int j = 0; j < k; j++) v = v * 1.0000001; o[get_global_id(0)] = v; }\n"
"kernel void chain_div(global double *o, int k) { double v = get_global_id(0) * 1e-3 + 1; for (int j = 0; j < k; j++) v = v / 1.0000001; o[get_global_id(0)] = v; }\n"
"kernel void chain_sqrt(global double *o, int k) { double v = get_global_id(0) * 1e-3 + 2; for (int j = 0; j < k; j++) v = sqrt(v) + 1.0; o[get_global_id(0)] = v; }\n"
"kernel void chain_f32(global float *o, int k) { float v = get_global_id(0) * 1e-3f, s = 1.0000001f; for (int j = 0; j < k; j++) v = fma(v, s, 1e-9f); o[get_global_id(0)] = v; }\n";

static uint64_t rng = 0x9e3779b97f4a7c15ull;
static uint64_t next(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }
static double bits(uint64_t u) { double d; memcpy(&d, &u, 8); return d; }
static uint64_t ubits(double d) { uint64_t u; memcpy(&u, &d, 8); return u; }
static float fbits(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

static double gen(int kind)
{
        static const double sp[] = { 0.0, -0.0, 1.0, -1.0, INFINITY, -INFINITY, NAN, 0.5, 2.0, 3.0,
                                     4.9406564584124654e-324, -4.9406564584124654e-324, 2.2250738585072014e-308,
                                     2.2250738585072009e-308, 1.7976931348623157e308, -1.7976931348623157e308,
                                     2147483647.5, -2147483648.5, 9.2233720368547758e18, 0.49999999999999994, 1.5, 2.5 };
        switch (kind % 6) {
        case 0: return bits(next());
        case 1: return ldexp((double)(int64_t)next() / 9.2233720368547758e18, (int)(next() % 80) - 40);
        case 2: return sp[next() % (sizeof sp / sizeof sp[0])];
        case 3: return bits(next() & 0x800fffffffffffffull); /* subnormal */
        case 4: return ldexp((double)(int64_t)next() / 9.2233720368547758e18, (int)(next() % 2100) - 1075);
        default: return (double)(int32_t)next() * (next() & 1 ? 0.25 : 1.0);
        }
}

static int same(uint64_t got, uint64_t want)
{
        double g = bits(got), w = bits(want);
        if (isnan(g) && isnan(w)) return 1;
        return got == want;
}

int main(int argc, char **argv)
{
        unsigned n = 1 << 16; int verbose = 0, timing = 1;
        for (int i = 1; i < argc; i++) {
                if (!strcmp(argv[i], "-n") && i + 1 < argc) n = strtoul(argv[++i], 0, 0);
                else if (!strcmp(argv[i], "-v")) verbose = 1;
                else if (!strcmp(argv[i], "-T")) timing = 0;
        }
        cl_platform_id plat; cl_device_id dev; cl_int err;
        CHECK(clGetPlatformIDs(1, &plat, NULL));
        CHECK(clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL));
        cl_device_fp_config cfg = 0; clGetDeviceInfo(dev, CL_DEVICE_DOUBLE_FP_CONFIG, sizeof cfg, &cfg, NULL);
        printf("DOUBLE_FP_CONFIG 0x%llx\n", (unsigned long long)cfg);
        cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err); CHECK(err);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, (cl_queue_properties[]){CL_QUEUE_PROPERTIES, CL_QUEUE_PROFILING_ENABLE, 0}, &err); CHECK(err);
        cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &err); CHECK(err);
        struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
        err = clBuildProgram(p, 1, &dev, "-cl-std=CL3.0", NULL, NULL);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        if (err) { char log[16384]; clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL); printf("BUILD FAIL %d\n%s\n", err, log); return 1; }
        printf("BUILD %.2fs\n", (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) * 1e-9);
        double *a = malloc(n * 8), *b = malloc(n * 8), *c = malloc(n * 8);
        for (unsigned i = 0; i < n; i++) {
                a[i] = gen(next()); b[i] = gen(next()); c[i] = gen(next());
                if (i % 7 == 0) b[i] = -a[i] * (1 + ldexp(1, -52 + (int)(next() % 4))); /* cancellation */
                if (i % 11 == 0) { a[i] = fabs(a[i]); } /* more valid sqrt */
        }
        cl_mem ma = clCreateBuffer(ctx, CL_MEM_COPY_HOST_PTR, n * 8, a, &err); CHECK(err);
        cl_mem mb = clCreateBuffer(ctx, CL_MEM_COPY_HOST_PTR, n * 8, b, &err); CHECK(err);
        cl_mem mc = clCreateBuffer(ctx, CL_MEM_COPY_HOST_PTR, n * 8, c, &err); CHECK(err);
        cl_mem mo = clCreateBuffer(ctx, CL_MEM_READ_WRITE, (size_t)n * 24 * 8, NULL, &err); CHECK(err);
        cl_kernel k = clCreateKernel(p, "ops", &err); CHECK(err);
        CHECK(clSetKernelArg(k, 0, sizeof ma, &ma)); CHECK(clSetKernelArg(k, 1, sizeof mb, &mb));
        CHECK(clSetKernelArg(k, 2, sizeof mc, &mc)); CHECK(clSetKernelArg(k, 3, sizeof mo, &mo));
        CHECK(clSetKernelArg(k, 4, 4, &n));
        size_t gs = (n + 63) / 64 * 64;
        CHECK(clEnqueueNDRangeKernel(q, k, 1, NULL, &gs, NULL, 0, NULL, NULL));
        uint64_t *o = malloc((size_t)n * 24 * 8);
        CHECK(clEnqueueReadBuffer(q, mo, CL_TRUE, 0, (size_t)n * 24 * 8, o, 0, NULL, NULL));
        static const char *names[24] = { "add", "sub", "mul", "div", "fma", "sqrt", "rcp", "i2d", "u2d", "l2d", "ul2d", "f2d",
                                         "d2f", "d2i_sat", "d2l_sat", "compare", "floor", "ceil", "trunc", "rint", "fmin", "fmax", "fabs", "copysign" };
        unsigned wrong[24] = {0}, total_wrong = 0;
        for (unsigned i = 0; i < n; i++) {
                double x = a[i], y = b[i], z = c[i];
                uint64_t e[24];
                e[0] = ubits(x + y); e[1] = ubits(x - y); e[2] = ubits(x * y); e[3] = ubits(x / y);
                e[4] = ubits(fma(x, y, z)); e[5] = ubits(sqrt(x)); e[6] = ubits(1.0 / x);
                int32_t iy = (int32_t)(uint32_t)ubits(y); e[7] = ubits((double)iy); e[8] = ubits((double)(uint32_t)ubits(y));
                e[9] = ubits((double)(int64_t)ubits(y)); e[10] = ubits((double)ubits(z));
                e[11] = ubits((double)fbits((uint32_t)ubits(z)));
                float fx = (float)x; uint32_t fu; memcpy(&fu, &fx, 4); e[12] = fu;
                e[13] = (uint64_t)(int64_t)(isnan(x) ? 0 : x >= 2147483647.0 ? 2147483647 : x <= -2147483648.0 ? INT32_MIN : (int32_t)x);
                e[14] = (uint64_t)(isnan(x) ? 0 : x >= 9.2233720368547758e18 ? INT64_MAX : x <= -9.2233720368547758e18 ? INT64_MIN : (int64_t)x);
                e[15] = (x < y) | ((x == y) << 1) | ((x <= y) << 2) | ((x != y) << 3) | (!!isnan(x) << 4) | (!!isinf(x) << 5);
                e[16] = ubits(floor(x)); e[17] = ubits(ceil(x)); e[18] = ubits(trunc(x)); e[19] = ubits(rint(x));
                /* OpenCL fmin/fmax: a NaN argument yields the other one (signalling NaNs included) */
                e[20] = ubits(isnan(y) ? x : isnan(x) ? y : fmin(x, y)); e[21] = ubits(isnan(y) ? x : isnan(x) ? y : fmax(x, y)); e[22] = ubits(fabs(x)); e[23] = ubits(copysign(x, y));
                for (int j = 0; j < 24; j++) {
                        uint64_t g = o[(size_t)i * 24 + j];
                        int ok = (j >= 12 && j <= 15) ? g == e[j] : same(g, e[j]);
                        if (j == 12 && !ok && isnan(x) && isnan(fbits((uint32_t)g))) ok = 1;
                        if (!ok) {
                                if (verbose && wrong[j] < 4)
                                        printf("  %s x=%a y=%a z=%a got=%016llx want=%016llx\n", names[j], x, y, z,
                                               (unsigned long long)g, (unsigned long long)e[j]);
                                wrong[j]++; total_wrong++;
                        }
                }
        }
        for (int j = 0; j < 24; j++) printf("OP %-8s wrong=%u of %u\n", names[j], wrong[j], n);
        printf("TOTAL wrong=%u\n", total_wrong);
        if (timing) {
                static const char *chains[] = { "chain_f32", "chain_fma", "chain_add", "chain_mul", "chain_div", "chain_sqrt" };
                int iters = 256; size_t g2 = 4096;
                for (unsigned t = 0; t < sizeof chains / sizeof chains[0]; t++) {
                        cl_kernel kk = clCreateKernel(p, chains[t], &err); CHECK(err);
                        CHECK(clSetKernelArg(kk, 0, sizeof mo, &mo)); CHECK(clSetKernelArg(kk, 1, 4, &iters));
                        cl_event ev; CHECK(clEnqueueNDRangeKernel(q, kk, 1, NULL, &g2, NULL, 0, NULL, &ev)); CHECK(clFinish(q));
                        CHECK(clEnqueueNDRangeKernel(q, kk, 1, NULL, &g2, NULL, 0, NULL, &ev)); CHECK(clFinish(q));
                        cl_ulong s, e2; clGetEventProfilingInfo(ev, CL_PROFILING_COMMAND_START, 8, &s, NULL);
                        clGetEventProfilingInfo(ev, CL_PROFILING_COMMAND_END, 8, &e2, NULL);
                        double ops = (double)g2 * iters;
                        printf("TIME %-10s %.3f ns/op (%.1f Mop/s)\n", chains[t], (e2 - s) / ops, ops / ((e2 - s) * 1e-3));
                }
        }
        return total_wrong ? 1 : 0;
}

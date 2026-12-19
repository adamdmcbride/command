// clcaps: writes the OpenCL capabilities of the first GPU device as JSON (for the adaptive
// render graph, R-0683), plus two measured numbers: fp32 FMA throughput and buffer copy bandwidth.
// Usage: clcaps KITNAME > caps-KITNAME.json. Kernels used have no barriers and no local memory.
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <CL/cl_ext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static cl_device_id dev;
static void jstr(const char *k, cl_device_info q, int last) {
    size_t n = 0; clGetDeviceInfo(dev, q, 0, NULL, &n);
    char *b = calloc(n + 1, 1); clGetDeviceInfo(dev, q, n, b, NULL);
    printf("  \"%s\": \"", k);
    for (char *p = b; *p; p++) { if (*p == '"' || *p == '\\') putchar('\\'); putchar(*p); }
    printf("\"%s\n", last ? "" : ",");
    free(b);
}
static cl_ulong u64(cl_device_info q, size_t sz) {
    cl_ulong v = 0; clGetDeviceInfo(dev, q, sz, &v, NULL); return v;
}
#define U(k, q, t) printf("  \"%s\": %llu,\n", k, (unsigned long long)u64(q, sizeof(t)))
static void jnv(const char *k, cl_device_info q) {     // cl_name_version array
    size_t n = 0; if (clGetDeviceInfo(dev, q, 0, NULL, &n) != CL_SUCCESS) n = 0;
    cl_name_version *v = malloc(n + 1); if (n) clGetDeviceInfo(dev, q, n, v, NULL);
    printf("  \"%s\": [", k);
    for (size_t i = 0; i < n / sizeof(*v); i++)
        printf("%s{\"name\": \"%s\", \"version\": \"%u.%u.%u\"}", i ? ", " : "", v[i].name,
               CL_VERSION_MAJOR(v[i].version), CL_VERSION_MINOR(v[i].version), CL_VERSION_PATCH(v[i].version));
    printf("],\n"); free(v);
}
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static const char *src =
"__kernel void fma32(__global float *o, float a, float b) {\n"
"  float x = get_global_id(0) * 1e-7f, y = x + 1.0f, z = x + 2.0f, w = x + 3.0f;\n"
"  for (int i = 0; i < 256; i++) { x = fma(x, a, b); y = fma(y, a, b); z = fma(z, a, b); w = fma(w, a, b); }\n"
"  o[get_global_id(0)] = x + y + z + w;\n"
"}\n"
"__kernel void mad32(__global float *o, float a, float b) {\n"
"  float x = get_global_id(0) * 1e-7f, y = x + 1.0f, z = x + 2.0f, w = x + 3.0f;\n"
"  for (int i = 0; i < 256; i++) { x = mad(x, a, b); y = mad(y, a, b); z = mad(z, a, b); w = mad(w, a, b); }\n"
"  o[get_global_id(0)] = x + y + z + w;\n"
"}\n"
"__kernel void copy4(__global const uint4 *s, __global uint4 *d) { d[get_global_id(0)] = s[get_global_id(0)]; }\n";

int main(int argc, char **argv) {
    cl_platform_id plat; cl_uint np = 0;
    if (clGetPlatformIDs(1, &plat, &np) != CL_SUCCESS || !np) { fprintf(stderr, "no platform\n"); return 1; }
    if (clGetDeviceIDs(plat, CL_DEVICE_TYPE_GPU, 1, &dev, NULL) != CL_SUCCESS) { fprintf(stderr, "no GPU\n"); return 1; }
    char pv[256] = ""; clGetPlatformInfo(plat, CL_PLATFORM_VERSION, sizeof pv, pv, NULL);
    printf("{\n  \"kit\": \"%s\",\n  \"api\": \"OpenCL\",\n  \"platform_version\": \"%s\",\n", argc > 1 ? argv[1] : "", pv);
    jstr("device", CL_DEVICE_NAME, 0); jstr("device_version", CL_DEVICE_VERSION, 0);
    jstr("driver_version", CL_DRIVER_VERSION, 0); jstr("profile", CL_DEVICE_PROFILE, 0);
    jnv("opencl_c_all_versions", CL_DEVICE_OPENCL_C_ALL_VERSIONS);
    jnv("opencl_c_features", CL_DEVICE_OPENCL_C_FEATURES);
    jnv("extensions", CL_DEVICE_EXTENSIONS_WITH_VERSION);
    jnv("il_versions", CL_DEVICE_ILS_WITH_VERSION);
    U("max_compute_units", CL_DEVICE_MAX_COMPUTE_UNITS, cl_uint);
    U("max_clock_mhz", CL_DEVICE_MAX_CLOCK_FREQUENCY, cl_uint);
    U("max_work_group_size", CL_DEVICE_MAX_WORK_GROUP_SIZE, size_t);
    size_t wi[3] = {0}; clGetDeviceInfo(dev, CL_DEVICE_MAX_WORK_ITEM_SIZES, sizeof wi, wi, NULL);
    printf("  \"max_work_item_sizes\": [%zu, %zu, %zu],\n", wi[0], wi[1], wi[2]);
    U("max_num_sub_groups", CL_DEVICE_MAX_NUM_SUB_GROUPS, cl_uint);
    U("address_bits", CL_DEVICE_ADDRESS_BITS, cl_uint);
    U("global_mem_bytes", CL_DEVICE_GLOBAL_MEM_SIZE, cl_ulong);
    U("max_mem_alloc_bytes", CL_DEVICE_MAX_MEM_ALLOC_SIZE, cl_ulong);
    U("local_mem_bytes", CL_DEVICE_LOCAL_MEM_SIZE, cl_ulong);
    U("max_constant_buffer_bytes", CL_DEVICE_MAX_CONSTANT_BUFFER_SIZE, cl_ulong);
    U("max_parameter_bytes", CL_DEVICE_MAX_PARAMETER_SIZE, size_t);
    U("mem_base_addr_align_bits", CL_DEVICE_MEM_BASE_ADDR_ALIGN, cl_uint);
    U("unified_memory", CL_DEVICE_HOST_UNIFIED_MEMORY, cl_bool);
    U("image_support", CL_DEVICE_IMAGE_SUPPORT, cl_bool);
    U("image2d_max_width", CL_DEVICE_IMAGE2D_MAX_WIDTH, size_t);
    U("image3d_max_width", CL_DEVICE_IMAGE3D_MAX_WIDTH, size_t);
    U("max_read_image_args", CL_DEVICE_MAX_READ_IMAGE_ARGS, cl_uint);
    U("max_write_image_args", CL_DEVICE_MAX_WRITE_IMAGE_ARGS, cl_uint);
    U("max_read_write_image_args", CL_DEVICE_MAX_READ_WRITE_IMAGE_ARGS, cl_uint);
    U("fp64_config", CL_DEVICE_DOUBLE_FP_CONFIG, cl_device_fp_config);
    U("fp16_config", CL_DEVICE_HALF_FP_CONFIG, cl_device_fp_config);
    U("svm_capabilities", CL_DEVICE_SVM_CAPABILITIES, cl_device_svm_capabilities);
    U("atomic_memory_capabilities", CL_DEVICE_ATOMIC_MEMORY_CAPABILITIES, cl_device_atomic_capabilities);
    U("device_enqueue_capabilities", CL_DEVICE_DEVICE_ENQUEUE_CAPABILITIES, cl_device_device_enqueue_capabilities);
    U("pipe_support", CL_DEVICE_PIPE_SUPPORT, cl_bool);
    U("generic_address_space", CL_DEVICE_GENERIC_ADDRESS_SPACE_SUPPORT, cl_bool);
    U("profiling_timer_resolution_ns", CL_DEVICE_PROFILING_TIMER_RESOLUTION, size_t);

    // measurements
    cl_int e; cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &e);
    cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &e);
    cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &e);
    double gflops = -1, madflops = -1, gbs = -1;
    if (clBuildProgram(p, 1, &dev, "", NULL, NULL) == CL_SUCCESS) {
        size_t n = 1 << 20;
        cl_mem o = clCreateBuffer(ctx, CL_MEM_READ_WRITE, n * 4, NULL, &e);
        cl_kernel k = clCreateKernel(p, "fma32", &e);
        float a = 0.999f, b = 0.001f;
        clSetKernelArg(k, 0, sizeof o, &o); clSetKernelArg(k, 1, 4, &a); clSetKernelArg(k, 2, 4, &b);
        clEnqueueNDRangeKernel(q, k, 1, NULL, &n, NULL, 0, NULL, NULL); clFinish(q);
        double t0 = now(); int reps = 5;
        for (int i = 0; i < reps; i++) clEnqueueNDRangeKernel(q, k, 1, NULL, &n, NULL, 0, NULL, NULL);
        clFinish(q); double dt = now() - t0;
        gflops = (double)n * 256 * 4 * 2 * reps / dt / 1e9;
        cl_kernel km = clCreateKernel(p, "mad32", &e);
        clSetKernelArg(km, 0, sizeof o, &o); clSetKernelArg(km, 1, 4, &a); clSetKernelArg(km, 2, 4, &b);
        clEnqueueNDRangeKernel(q, km, 1, NULL, &n, NULL, 0, NULL, NULL); clFinish(q);
        t0 = now();
        for (int i = 0; i < reps; i++) clEnqueueNDRangeKernel(q, km, 1, NULL, &n, NULL, 0, NULL, NULL);
        clFinish(q); dt = now() - t0;
        madflops = (double)n * 256 * 4 * 2 * reps / dt / 1e9;
        size_t m = 16 << 20;  // bytes
        cl_mem s = clCreateBuffer(ctx, CL_MEM_READ_WRITE, m, NULL, &e), d = clCreateBuffer(ctx, CL_MEM_READ_WRITE, m, NULL, &e);
        cl_uint z = 1; clEnqueueFillBuffer(q, s, &z, 4, 0, m, 0, NULL, NULL);
        cl_kernel c = clCreateKernel(p, "copy4", &e);
        clSetKernelArg(c, 0, sizeof s, &s); clSetKernelArg(c, 1, sizeof d, &d);
        size_t g = m / 16;
        clEnqueueNDRangeKernel(q, c, 1, NULL, &g, NULL, 0, NULL, NULL); clFinish(q);
        t0 = now(); reps = 10;
        for (int i = 0; i < reps; i++) clEnqueueNDRangeKernel(q, c, 1, NULL, &g, NULL, 0, NULL, NULL);
        clFinish(q); dt = now() - t0;
        gbs = 2.0 * m * reps / dt / 1e9;
    }
    printf("  \"measured\": {\"fp32_fma_gflops\": %.2f, \"fp32_mad_gflops\": %.2f, \"copy_gb_per_s\": %.2f, \"note\": \"wall clock incl. launch, 1M items x 256 x 4 ops; fma() is correctly rounded (no fused hardware fma: emulated), mad() maps to the hardware; 16 MiB uint4 copy\"}\n}\n", gflops, madflops, gbs);
    return 0;
}

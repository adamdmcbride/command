// SPDX-License-Identifier: MIT
// svm: coarse-grained SVM on the GPU. Pointers must be equal on host and device: the kernel
// follows SVM pointers stored inside SVM memory (a linked list), copies and fills go through
// clEnqueueSVMMemcpy/MemFill, and host access goes through clEnqueueSVMMap/Unmap.
// Prints "SVM caps", the pointers, and "SVM wrong=N" (0 = all values right).
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)

static const char *src =
"typedef struct node { global struct node *next; int value; } node;\n"
"kernel void walk(global node *head, global int *out, int n) {\n"
"  int i = get_global_id(0);\n"
"  global node *p = head;\n"
"  for (int k = 0; k < i % n; k++) p = p->next;\n"
"  out[i] = p->value * 2 + (p->next == head + ((i % n) + 1) % n);\n"
"}\n"
"kernel void scale(global int *a, global int *b) { int i = get_global_id(0); b[i] = a[i] * 3 + 1; }\n";

int main(void)
{
        cl_platform_id plat; cl_device_id dev; cl_int err;
        CHECK(clGetPlatformIDs(1, &plat, NULL));
        CHECK(clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL));
        cl_device_svm_capabilities caps = 0;
        CHECK(clGetDeviceInfo(dev, CL_DEVICE_SVM_CAPABILITIES, sizeof caps, &caps, NULL));
        printf("SVM caps 0x%llx (coarse %d fine-buffer %d fine-system %d atomics %d)\n",
               (unsigned long long)caps, !!(caps & CL_DEVICE_SVM_COARSE_GRAIN_BUFFER),
               !!(caps & CL_DEVICE_SVM_FINE_GRAIN_BUFFER), !!(caps & CL_DEVICE_SVM_FINE_GRAIN_SYSTEM),
               !!(caps & CL_DEVICE_SVM_ATOMICS));
        if (!(caps & CL_DEVICE_SVM_COARSE_GRAIN_BUFFER)) return 1;
        cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err); CHECK(err);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &err); CHECK(err);
        cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &err); CHECK(err);
        err = clBuildProgram(p, 1, &dev, "-cl-std=CL3.0", NULL, NULL);
        if (err) {
                char log[8192]; clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL);
                printf("BUILD LOG:\n%s\nFAIL build %d\n", log, err); return 1;
        }
        cl_kernel kw = clCreateKernel(p, "walk", &err); CHECK(err);
        cl_kernel ks = clCreateKernel(p, "scale", &err); CHECK(err);

        enum { N = 64, G = 4096 };
        struct node { uint32_t next; int32_t value; };   /* device pointers are 32-bit */
        struct node *list = clSVMAlloc(ctx, CL_MEM_READ_WRITE, N * sizeof *list, 0);
        int *out = clSVMAlloc(ctx, CL_MEM_READ_WRITE, G * sizeof(int), 0);
        int *a = clSVMAlloc(ctx, CL_MEM_READ_WRITE, G * sizeof(int), 4096);
        int *b = clSVMAlloc(ctx, CL_MEM_READ_WRITE, G * sizeof(int), 0);
        printf("SVM pointers %p %p %p %p\n", (void *)list, (void *)out, (void *)a, (void *)b);
        if (!list || !out || !a || !b) { printf("FAIL clSVMAlloc\n"); return 2; }
        if ((uintptr_t)list >> 32) { printf("FAIL pointer above 4 GiB\n"); return 2; }

        CHECK(clEnqueueSVMMap(q, CL_TRUE, CL_MAP_WRITE_INVALIDATE_REGION, list, N * sizeof *list, 0, NULL, NULL));
        for (int i = 0; i < N; i++) { list[i].next = (uint32_t)(uintptr_t)&list[(i + 1) % N]; list[i].value = 100 + i; }
        CHECK(clEnqueueSVMUnmap(q, list, 0, NULL, NULL));
        CHECK(clEnqueueSVMMap(q, CL_TRUE, CL_MAP_WRITE_INVALIDATE_REGION, a, G * sizeof(int), 0, NULL, NULL));
        for (int i = 0; i < G; i++) a[i] = i;
        CHECK(clEnqueueSVMUnmap(q, a, 0, NULL, NULL));

        int n = N;
        CHECK(clSetKernelArgSVMPointer(kw, 0, list));
        CHECK(clSetKernelArgSVMPointer(kw, 1, out));
        CHECK(clSetKernelArg(kw, 2, sizeof n, &n));
        size_t g = G;
        CHECK(clEnqueueNDRangeKernel(q, kw, 1, NULL, &g, NULL, 0, NULL, NULL));
        CHECK(clSetKernelArgSVMPointer(ks, 0, a));
        CHECK(clSetKernelArgSVMPointer(ks, 1, b));
        CHECK(clEnqueueNDRangeKernel(q, ks, 1, NULL, &g, NULL, 0, NULL, NULL));
        /* b[G/2..] = a[0..G/2) copied by the device, then a fill over the last 16 words */
        CHECK(clEnqueueSVMMemcpy(q, CL_FALSE, b + G / 2, a, G / 2 * sizeof(int), 0, NULL, NULL));
        int pat = 0x5a5a5a5a;
        CHECK(clEnqueueSVMMemFill(q, b + G - 16, &pat, sizeof pat, 16 * sizeof(int), 0, NULL, NULL));
        CHECK(clFinish(q));

        int wrong = 0;
        CHECK(clEnqueueSVMMap(q, CL_TRUE, CL_MAP_READ, out, G * sizeof(int), 0, NULL, NULL));
        for (int i = 0; i < G; i++) wrong += out[i] != (100 + i % N) * 2 + 1;
        printf("walk out[0..3] %d %d %d %d\n", out[0], out[1], out[2], out[3]);
        CHECK(clEnqueueSVMUnmap(q, out, 0, NULL, NULL));
        CHECK(clEnqueueSVMMap(q, CL_TRUE, CL_MAP_READ, b, G * sizeof(int), 0, NULL, NULL));
        for (int i = 0; i < G; i++) {
                int want = i >= G - 16 ? pat : i >= G / 2 ? i - G / 2 : i * 3 + 1;
                wrong += b[i] != want;
        }
        printf("scale b[0..2] %d %d %d  b[G/2] %d  b[G-1] 0x%x\n", b[0], b[1], b[2], b[G / 2], b[G - 1]);
        CHECK(clEnqueueSVMUnmap(q, b, 0, NULL, NULL));
        CHECK(clFinish(q));
        clSVMFree(ctx, list); clSVMFree(ctx, out); clSVMFree(ctx, a); clSVMFree(ctx, b);
        printf("SVM wrong=%d\n", wrong);
        return wrong != 0;
}

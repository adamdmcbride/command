// SPDX-License-Identifier: MIT
// clk: builds an OpenCL C (or SPIR-V with -il) file, runs every kernel (or -k NAME) once over
// -g GLOBAL items (-l LOCAL), with each pointer argument bound to a zeroed 1 MiB buffer (local
// pointers get 4 KiB), scalars set to -s VALUE (default 0). After the run it prints
// "KERNEL name arg i: first words" for global buffers, so kernels can report results by writing
// them to their first argument. Used under the no-device shim (compile path only) and on the GPU.
//   clk [-o "build options"] [-k name] [-g N] [-l N] [-s v] [-w words] [-il] file
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { printf("FAIL %s = %d (line %d)\n", #x, e_, __LINE__); exit(2); } } while (0)

static char *slurp(const char *path, size_t *len)
{
        FILE *f = fopen(path, "rb");
        if (!f) { perror(path); exit(2); }
        fseek(f, 0, SEEK_END); *len = ftell(f); fseek(f, 0, SEEK_SET);
        char *s = calloc(1, *len + 1);
        if (fread(s, 1, *len, f) != *len) exit(2);
        fclose(f);
        return s;
}

int main(int argc, char **argv)
{
        const char *opts = "-cl-kernel-arg-info", *only = NULL, *file = NULL;
        size_t global = 64, local = 0; long sval = 0; int words = 8, il = 0;
        char optbuf[4096];
        for (int i = 1; i < argc; i++) {
                if (!strcmp(argv[i], "-o") && i + 1 < argc) { snprintf(optbuf, sizeof optbuf, "-cl-kernel-arg-info %s", argv[++i]); opts = optbuf; }
                else if (!strcmp(argv[i], "-k") && i + 1 < argc) only = argv[++i];
                else if (!strcmp(argv[i], "-g") && i + 1 < argc) global = strtoul(argv[++i], 0, 0);
                else if (!strcmp(argv[i], "-l") && i + 1 < argc) local = strtoul(argv[++i], 0, 0);
                else if (!strcmp(argv[i], "-s") && i + 1 < argc) sval = strtol(argv[++i], 0, 0);
                else if (!strcmp(argv[i], "-w") && i + 1 < argc) words = atoi(argv[++i]);
                else if (!strcmp(argv[i], "-il")) il = 1;
                else file = argv[i];
        }
        if (!file) { fprintf(stderr, "usage: clk [-o opts] [-k name] [-g N] [-l N] [-s v] [-w n] [-il] file\n"); return 2; }
        cl_platform_id plat; cl_device_id dev; cl_int err;
        CHECK(clGetPlatformIDs(1, &plat, NULL));
        CHECK(clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL));
        cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err); CHECK(err);
        cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &err); CHECK(err);
        size_t len; char *src = slurp(file, &len);
        cl_program p = il ? clCreateProgramWithIL(ctx, src, len, &err)
                          : clCreateProgramWithSource(ctx, 1, (const char **)&src, &len, &err);
        CHECK(err);
        err = clBuildProgram(p, 1, &dev, opts, NULL, NULL);
        size_t lsz; clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, 0, NULL, &lsz);
        char *log = malloc(lsz + 1); clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, lsz, log, NULL); log[lsz] = 0;
        if (lsz > 1) printf("BUILD LOG:\n%s\n", log);
        if (err) { printf("FAIL build %d\n", err); return 1; }
        cl_uint nk; CHECK(clCreateKernelsInProgram(p, 0, NULL, &nk));
        cl_kernel *ks = calloc(nk, sizeof *ks); CHECK(clCreateKernelsInProgram(p, nk, ks, NULL));
        int ran = 0;
        for (cl_uint k = 0; k < nk; k++) {
                char name[256]; CHECK(clGetKernelInfo(ks[k], CL_KERNEL_FUNCTION_NAME, sizeof name, name, NULL));
                if (only && strcmp(only, name)) continue;
                cl_uint na; CHECK(clGetKernelInfo(ks[k], CL_KERNEL_NUM_ARGS, sizeof na, &na, NULL));
                cl_mem bufs[64] = {0};
                for (cl_uint a = 0; a < na && a < 64; a++) {
                        cl_kernel_arg_address_qualifier aq; char tn[256];
                        CHECK(clGetKernelArgInfo(ks[k], a, CL_KERNEL_ARG_ADDRESS_QUALIFIER, sizeof aq, &aq, NULL));
                        CHECK(clGetKernelArgInfo(ks[k], a, CL_KERNEL_ARG_TYPE_NAME, sizeof tn, tn, NULL));
                        if (aq == CL_KERNEL_ARG_ADDRESS_LOCAL) {
                                CHECK(clSetKernelArg(ks[k], a, 4096, NULL));
                        } else if (strchr(tn, '*')) {
                                bufs[a] = clCreateBuffer(ctx, CL_MEM_READ_WRITE, 1 << 20, NULL, &err); CHECK(err);
                                cl_uint z = 0; CHECK(clEnqueueFillBuffer(q, bufs[a], &z, 4, 0, 1 << 20, 0, NULL, NULL));
                                CHECK(clSetKernelArg(ks[k], a, sizeof(cl_mem), &bufs[a]));
                        } else {
                                long long v = sval; char big[128]; memset(big, 0, sizeof big); memcpy(big, &v, 8);
                                size_t sz = 4;
                                if (strstr(tn, "long") || strstr(tn, "double") || strstr(tn, "size_t")) sz = 8;
                                if (strstr(tn, "char")) sz = 1;
                                if (strstr(tn, "short") || strstr(tn, "half")) sz = 2;
                                const char *d = tn + strcspn(tn, "0123456789");
                                if (*d) sz *= (size_t)atoi(d) == 3 ? 4 : (size_t)atoi(d);
                                err = clSetKernelArg(ks[k], a, sz, big);
                                if (err) { printf("FAIL setarg %s %u %s size %zu: %d\n", name, a, tn, sz, err); return 2; }
                        }
                }
                err = clEnqueueNDRangeKernel(q, ks[k], 1, NULL, &global, local ? &local : NULL, 0, NULL, NULL);
                if (err) { printf("FAIL enqueue %s: %d\n", name, err); return 2; }
                CHECK(clFinish(q));
                for (cl_uint a = 0; a < na && a < 64; a++) {
                        if (!bufs[a]) continue;
                        unsigned w[256]; int n = words > 256 ? 256 : words;
                        CHECK(clEnqueueReadBuffer(q, bufs[a], CL_TRUE, 0, n * 4, w, 0, NULL, NULL));
                        printf("KERNEL %s arg %u:", name, a);
                        for (int i = 0; i < n; i++) printf(" %08x", w[i]);
                        printf("\n");
                        clReleaseMemObject(bufs[a]);
                }
                ran++;
        }
        printf("DONE kernels=%d\n", ran);
        return 0;
}

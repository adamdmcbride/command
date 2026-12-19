/* cl_khr_external_semaphore_opaque_fd probe: queries, export opaque fd, import it into a second
 * semaphore, signal/wait ordering across two queues with a kernel, error cases. */
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <CL/cl_ext.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define FN(name) name##_fn p##name = (name##_fn)clGetExtensionFunctionAddressForPlatform(plat, #name)
static const char *src = "kernel void k(global int *o, int v){ o[get_global_id(0)] = o[get_global_id(0)] * 2 + v; }";
int main(void) {
  int finish = getenv("SEMOPQ_FINISH") && atoi(getenv("SEMOPQ_FINISH"));
  cl_platform_id plat; cl_device_id dev; cl_int e;
  clGetPlatformIDs(1, &plat, NULL);
  clGetDeviceIDs(plat, CL_DEVICE_TYPE_GPU, 1, &dev, NULL);
  char ext[16384]; clGetDeviceInfo(dev, CL_DEVICE_EXTENSIONS, sizeof ext, ext, NULL);
  CHECK(strstr(ext, "cl_khr_external_semaphore_opaque_fd"), "ext missing");
  cl_external_semaphore_handle_type_khr ht[4]; size_t sz = 0;
  e = clGetDeviceInfo(dev, CL_DEVICE_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR, sizeof ht, ht, &sz);
  int has = 0; for (size_t i = 0; i < sz / sizeof ht[0]; i++) has |= ht[i] == CL_SEMAPHORE_HANDLE_OPAQUE_FD_KHR;
  CHECK(e == 0 && has, "export types e=%d", e);
  e = clGetDeviceInfo(dev, CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR, sizeof ht, ht, &sz);
  has = 0; for (size_t i = 0; i < sz / sizeof ht[0]; i++) has |= ht[i] == CL_SEMAPHORE_HANDLE_OPAQUE_FD_KHR;
  CHECK(e == 0 && has, "import types e=%d", e);
  FN(clCreateSemaphoreWithPropertiesKHR); FN(clEnqueueSignalSemaphoresKHR); FN(clEnqueueWaitSemaphoresKHR);
  FN(clGetSemaphoreHandleForTypeKHR); FN(clReleaseSemaphoreKHR); FN(clGetSemaphoreInfoKHR); FN(clReImportSemaphoreSyncFdKHR);
  cl_context ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &e);
  cl_command_queue q1 = clCreateCommandQueueWithProperties(ctx, dev, NULL, &e);
  cl_command_queue q2 = clCreateCommandQueueWithProperties(ctx, dev, NULL, &e);
  cl_semaphore_properties_khr ep[] = { CL_SEMAPHORE_TYPE_KHR, CL_SEMAPHORE_TYPE_BINARY_KHR,
    CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR, CL_SEMAPHORE_HANDLE_OPAQUE_FD_KHR, CL_SEMAPHORE_EXPORT_HANDLE_TYPES_LIST_END_KHR, 0 };
  cl_semaphore_khr a = pclCreateSemaphoreWithPropertiesKHR(ctx, ep, &e);
  CHECK(a && e == 0, "create exportable e=%d", e);
  cl_bool exportable = 0; pclGetSemaphoreInfoKHR(a, CL_SEMAPHORE_EXPORTABLE_KHR, sizeof exportable, &exportable, NULL);
  CHECK(exportable, "not exportable");
  cl_external_semaphore_handle_type_khr qt = 0; sz = 0;
  e = pclGetSemaphoreInfoKHR(a, CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR, sizeof qt, &qt, &sz);
  CHECK(e == 0 && sz == sizeof qt && qt == CL_SEMAPHORE_HANDLE_OPAQUE_FD_KHR, "export types info e=%d sz=%zu", e, sz);
  int fd = -1; e = pclGetSemaphoreHandleForTypeKHR(a, dev, CL_SEMAPHORE_HANDLE_OPAQUE_FD_KHR, sizeof fd, &fd, NULL);
  CHECK(e == 0 && fd >= 0, "export fd e=%d fd=%d", e, fd);
  int fd2 = -1; e = pclGetSemaphoreHandleForTypeKHR(a, dev, CL_SEMAPHORE_HANDLE_SYNC_FD_KHR, sizeof fd2, &fd2, NULL);
  CHECK(e == CL_INVALID_VALUE, "wrong type export e=%d", e);
  cl_semaphore_properties_khr ip[] = { CL_SEMAPHORE_TYPE_KHR, CL_SEMAPHORE_TYPE_BINARY_KHR, CL_SEMAPHORE_HANDLE_OPAQUE_FD_KHR, (cl_semaphore_properties_khr)fd, 0 };
  cl_semaphore_khr b = pclCreateSemaphoreWithPropertiesKHR(ctx, ip, &e);
  CHECK(b && e == 0, "import e=%d", e);
  e = pclReImportSemaphoreSyncFdKHR(b, NULL, -1);
  CHECK(e == CL_INVALID_SEMAPHORE_KHR, "reimport sync fd on opaque e=%d", e);
  cl_semaphore_properties_khr bad[] = { CL_SEMAPHORE_TYPE_KHR, CL_SEMAPHORE_TYPE_BINARY_KHR, CL_SEMAPHORE_HANDLE_OPAQUE_FD_KHR, (cl_semaphore_properties_khr)-1, 0 };
  cl_semaphore_khr c = pclCreateSemaphoreWithPropertiesKHR(ctx, bad, &e);
  CHECK(!c && e == CL_INVALID_PROPERTY, "bad fd e=%d", e);
  /* ordering: q1 kernel(v=1) then signal a; q2 waits b (same syncobj) then kernel(v=3). Result o*2+1 then *2+3 */
  cl_program p = clCreateProgramWithSource(ctx, 1, &src, NULL, &e);
  e = clBuildProgram(p, 1, &dev, NULL, NULL, NULL); CHECK(e == 0, "build %d", e);
  cl_kernel k = clCreateKernel(p, "k", &e);
  enum { N = 4096 }; int *h = malloc(N * 4); for (int i = 0; i < N; i++) h[i] = i;
  cl_mem m = clCreateBuffer(ctx, CL_MEM_READ_WRITE | CL_MEM_COPY_HOST_PTR, N * 4, h, &e);
  int ok = 1;
  for (int it = 0; it < 8; it++) {
    int v1 = 1, v2 = 3; size_t g = N;
    clSetKernelArg(k, 0, sizeof m, &m); clSetKernelArg(k, 1, 4, &v1);
    e = clEnqueueNDRangeKernel(q1, k, 1, NULL, &g, NULL, 0, NULL, NULL); if (e) ok = 0;
    e = pclEnqueueSignalSemaphoresKHR(q1, 1, &a, NULL, 0, NULL, NULL); if (e) { ok = 0; printf("signal e=%d\n", e); }
    /* The wait is enqueued without finishing q1: v3d_fence_server_sync waits for the signal's
     * fence to be attached (standards semwait, std-next 369ee13). SEMOPQ_FINISH=1 restores the
     * old submit-first order for kits without it. */
    if (finish) clFinish(q1); else clFlush(q1);
    e = pclEnqueueWaitSemaphoresKHR(q2, 1, &b, NULL, 0, NULL, NULL); if (e) { ok = 0; printf("wait e=%d\n", e); }
    clSetKernelArg(k, 1, 4, &v2);
    e = clEnqueueNDRangeKernel(q2, k, 1, NULL, &g, NULL, 0, NULL, NULL); if (e) ok = 0;
    clFinish(q2); clFinish(q1);
    for (int i = 0; i < N; i++) h[i] = (h[i] * 2 + 1) * 2 + 3;
  }
  int *r = malloc(N * 4); clEnqueueReadBuffer(q1, m, CL_TRUE, 0, N * 4, r, 0, NULL, NULL);
  int bad_i = -1; for (int i = 0; i < N; i++) if (r[i] != h[i]) { bad_i = i; break; }
  CHECK(ok && bad_i < 0, "ordering values (first bad %d)", bad_i);
  /* signal on imported b, wait on exported a */
  e = pclEnqueueSignalSemaphoresKHR(q2, 1, &b, NULL, 0, NULL, NULL); CHECK(e == 0, "signal b %d", e);
  if (finish) clFinish(q2); else clFlush(q2);
  e = pclEnqueueWaitSemaphoresKHR(q1, 1, &a, NULL, 0, NULL, NULL); CHECK(e == 0, "wait a %d", e);
  CHECK(clFinish(q1) == 0 && clFinish(q2) == 0, "finish");
  pclReleaseSemaphoreKHR(b); pclReleaseSemaphoreKHR(a);
  printf("SEMOPQ%s %s %d/%d\n", finish ? " (finish mode)" : "", fails ? "FAILED" : "ALL PASS", checks - fails, checks);
  return fails != 0;
}

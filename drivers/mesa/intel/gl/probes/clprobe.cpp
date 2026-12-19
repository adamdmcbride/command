#include <algorithm>
// clprobe: OpenCL checks with exact CPU references, for rusticl on crocus (Haswell).
// LIBS: -lOpenCL
// Usage: clprobe [test ...]   (no args = all). Prints one line per test and a summary.
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>

#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <random>
#include <string>
#include <vector>

static cl_context ctx;
static cl_command_queue q;
static cl_device_id dev;
static int failures;

#define CK(x) do { cl_int e_ = (x); if (e_ != CL_SUCCESS) { std::printf("  CL error %d at %s:%d: %s\n", e_, __FILE__, __LINE__, #x); return false; } } while (0)

static std::string dev_str(cl_device_info p) {
  size_t n = 0; clGetDeviceInfo(dev, p, 0, nullptr, &n);
  std::string s(n, '\0'); clGetDeviceInfo(dev, p, n, s.data(), nullptr);
  while (!s.empty() && s.back() == '\0') s.pop_back();
  return s;
}
template <class T> static T dev_val(cl_device_info p) { T v{}; clGetDeviceInfo(dev, p, sizeof v, &v, nullptr); return v; }
static bool has_ext(const char *e) { return dev_str(CL_DEVICE_EXTENSIONS).find(e) != std::string::npos; }

static cl_kernel build(const char *src, const char *name, const char *opts = "") {
  cl_int e;
  cl_program p = clCreateProgramWithSource(ctx, 1, &src, nullptr, &e);
  if (e) { std::printf("  create program %d\n", e); return nullptr; }
  e = clBuildProgram(p, 1, &dev, opts, nullptr, nullptr);
  if (e) {
    size_t n = 0; clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, 0, nullptr, &n);
    std::string log(n, '\0'); clGetProgramBuildInfo(p, dev, CL_PROGRAM_BUILD_LOG, n, log.data(), nullptr);
    std::printf("  build %d: %s\n", e, log.c_str()); return nullptr;
  }
  cl_kernel k = clCreateKernel(p, name, &e);
  if (e) std::printf("  kernel %s: %d\n", name, e);
  clReleaseProgram(p);
  return k;
}

static cl_mem buf(size_t n, const void *init = nullptr) {
  cl_int e;
  cl_mem m = clCreateBuffer(ctx, CL_MEM_READ_WRITE | (init ? CL_MEM_COPY_HOST_PTR : 0), n, const_cast<void *>(init), &e);
  return e ? nullptr : m;
}

template <class T> static bool readback(cl_mem m, std::vector<T> &v) {
  CK(clEnqueueReadBuffer(q, m, CL_TRUE, 0, v.size() * sizeof(T), v.data(), 0, nullptr, nullptr));
  return true;
}

static bool run1(cl_kernel k, size_t g, size_t l = 0) {
  CK(clEnqueueNDRangeKernel(q, k, 1, nullptr, &g, l ? &l : nullptr, 0, nullptr, nullptr));
  CK(clFinish(q));
  return true;
}

template <class T> static int mismatches(const std::vector<T> &a, const std::vector<T> &b) {
  int n = 0;
  for (size_t i = 0; i < a.size(); i++)
    if (std::memcmp(&a[i], &b[i], sizeof(T))) {
      if (n < 3) {
        uint64_t x = 0, y = 0; std::memcpy(&x, &a[i], sizeof(T) < 8 ? sizeof(T) : 8); std::memcpy(&y, &b[i], sizeof(T) < 8 ? sizeof(T) : 8);
        std::printf("  [%zu] got 0x%" PRIx64 " want 0x%" PRIx64 "\n", i, x, y);
      }
      n++;
    }
  if (n) std::printf("  %d of %zu differ\n", n, a.size());
  return n;
}

// ---- tests ---------------------------------------------------------------------------------
static bool t_vadd() {
  const int N = 1 << 20;
  std::vector<uint32_t> a(N), b(N), r(N), ref(N);
  for (int i = 0; i < N; i++) { a[i] = i * 2654435761u; b[i] = i ^ 0x5a5a5a5au; ref[i] = a[i] + b[i]; }
  cl_kernel k = build("kernel void f(global const uint4 *a, global const uint4 *b, global uint4 *r)"
                      "{ size_t i = get_global_id(0); r[i] = a[i] + b[i]; }", "f");
  if (!k) return false;
  cl_mem A = buf(N * 4, a.data()), B = buf(N * 4, b.data()), R = buf(N * 4);
  clSetKernelArg(k, 0, sizeof A, &A); clSetKernelArg(k, 1, sizeof B, &B); clSetKernelArg(k, 2, sizeof R, &R);
  if (!run1(k, N / 4) || !readback(R, r)) return false;
  clReleaseMemObject(A); clReleaseMemObject(B); clReleaseMemObject(R); clReleaseKernel(k);
  return mismatches(r, ref) == 0;
}

static bool t_bytes() {  // 8/16-bit global loads and stores, odd offsets
  const int N = 65537;
  std::vector<uint8_t> a(N), r8(N), ref8(N); std::vector<uint16_t> r16(N), ref16(N);
  for (int i = 0; i < N; i++) { a[i] = (uint8_t)(i * 37 + 11); }
  for (int i = 0; i < N; i++) { ref8[i] = (uint8_t)(a[(i * 7) % N] ^ i); ref16[i] = (uint16_t)(a[i] * 300 + (i & 0xff)); }
  cl_kernel k = build("kernel void f(global const uchar *a, global uchar *r8, global ushort *r16, int n)"
                      "{ int i = get_global_id(0); if (i >= n) return; r8[i] = a[(i * 7) % n] ^ (uchar)i;"
                      "  r16[i] = (ushort)(a[i] * 300 + (i & 0xff)); }", "f");
  if (!k) return false;
  cl_mem A = buf(N, a.data()), R8 = buf(N), R16 = buf(N * 2);
  int n = N;
  clSetKernelArg(k, 0, sizeof A, &A); clSetKernelArg(k, 1, sizeof R8, &R8); clSetKernelArg(k, 2, sizeof R16, &R16); clSetKernelArg(k, 3, 4, &n);
  if (!run1(k, (N + 63) / 64 * 64, 64) || !readback(R8, r8) || !readback(R16, r16)) return false;
  return mismatches(r8, ref8) + mismatches(r16, ref16) == 0;
}

static bool t_vload() {  // vload3/vstore3 at unaligned element offsets, float
  const int N = 3 * 4099;
  std::vector<float> a(N + 3), r(N + 3, 0.f), ref(N + 3, 0.f);
  for (int i = 0; i < N + 3; i++) a[i] = (float)i * 0.25f - 100.f;
  for (int i = 0; i < N / 3; i++) for (int c = 0; c < 3; c++) ref[1 + 3 * i + c] = a[1 + 3 * i + c] * 2.f + 1.f;
  cl_kernel k = build("kernel void f(global const float *a, global float *r)"
                      "{ int i = get_global_id(0); float3 v = vload3(i, a + 1); vstore3(v * 2.0f + 1.0f, i, r + 1); }", "f");
  if (!k) return false;
  cl_mem A = buf(a.size() * 4, a.data()), R = buf(r.size() * 4, r.data());
  clSetKernelArg(k, 0, sizeof A, &A); clSetKernelArg(k, 1, sizeof R, &R);
  if (!run1(k, N / 3) || !readback(R, r)) return false;
  return mismatches(r, ref) == 0;
}

static bool t_atomics() {
  const int N = 1 << 18;
  cl_kernel k = build(
      "kernel void f(volatile global int *c, volatile global uint *m, global int *x, global int *lock, global int *crit)"
      "{ int i = get_global_id(0); atomic_add(&c[0], 1); atomic_sub(&c[1], 2); atomic_inc(&c[2]); atomic_dec(&c[3]);"
      "  atomic_max(&c[4], i); atomic_min(&c[5], -i); atomic_or(&m[0], 1u << (i & 31)); atomic_and(&m[1], ~(1u << (i & 31)));"
      "  atomic_xor(&m[2], (uint)i); atomic_max((volatile global uint *)&m[3], (uint)i * 3u);"
      "  x[i] = atomic_xchg(&c[6], i) >= 0 ? 1 : 0;"
      "  if ((i & 1023) == 0) { while (atomic_cmpxchg(lock, 0, 1) != 0) {} crit[0] += 1; mem_fence(CLK_GLOBAL_MEM_FENCE); atomic_xchg(lock, 0); } }",
      "f");
  if (!k) return false;
  std::vector<int> c = {0, 0, 0, 0, INT32_MIN, INT32_MAX, 0}; std::vector<uint32_t> m = {0, 0xffffffffu, 0, 0};
  std::vector<int> x(N), z1(1, 0), z2(1, 0);
  cl_mem C = buf(c.size() * 4, c.data()), M = buf(m.size() * 4, m.data()), X = buf(N * 4), L = buf(4, z1.data()), CR = buf(4, z2.data());
  clSetKernelArg(k, 0, sizeof C, &C); clSetKernelArg(k, 1, sizeof M, &M); clSetKernelArg(k, 2, sizeof X, &X);
  clSetKernelArg(k, 3, sizeof L, &L); clSetKernelArg(k, 4, sizeof CR, &CR);
  if (!run1(k, N, 64) || !readback(C, c) || !readback(M, m) || !readback(X, x) || !readback(CR, z2)) return false;
  uint32_t xr = 0; for (int i = 0; i < N; i++) xr ^= (uint32_t)i;
  bool ok = c[0] == N && c[1] == -2 * N && c[2] == N && c[3] == -N && c[4] == N - 1 && c[5] == -(N - 1) &&
            m[0] == 0xffffffffu && m[1] == 0 && m[2] == xr && m[3] == (uint32_t)(N - 1) * 3u && z2[0] == N / 1024;
  int seen = 0; for (int v : x) seen += v; ok = ok && seen == N;
  if (!ok) std::printf("  c=%d %d %d %d %d %d m=%08x %08x %08x %08x crit=%d\n", c[0], c[1], c[2], c[3], c[4], c[5], m[0], m[1], m[2], m[3], z2[0]);
  return ok;
}

static bool t_local() {  // __local reduction with barriers, plus a dynamic __local argument
  const int G = 1 << 16, L = 256;
  std::vector<uint32_t> a(G), r(G / L), ref(G / L, 0);
  for (int i = 0; i < G; i++) { a[i] = i * 7 + 3; ref[i / L] += a[i]; }
  cl_kernel k = build("kernel void f(global const uint *a, global uint *r, local uint *dyn)"
                      "{ local uint s[256]; int l = get_local_id(0); s[l] = a[get_global_id(0)]; dyn[l] = 1;"
                      "  barrier(CLK_LOCAL_MEM_FENCE);"
                      "  for (int o = 128; o > 0; o >>= 1) { if (l < o) s[l] += s[l + o] * dyn[l + o]; barrier(CLK_LOCAL_MEM_FENCE); }"
                      "  if (l == 0) r[get_group_id(0)] = s[0]; }", "f");
  if (!k) return false;
  cl_mem A = buf(G * 4, a.data()), R = buf(r.size() * 4);
  clSetKernelArg(k, 0, sizeof A, &A); clSetKernelArg(k, 1, sizeof R, &R); clSetKernelArg(k, 2, L * 4, nullptr);
  if (!run1(k, G, L) || !readback(R, r)) return false;
  return mismatches(r, ref) == 0;
}

static bool t_int64() {
  const int N = 4096;
  std::vector<uint64_t> a(N), b(N), r(N * 6), ref(N * 6);
  uint64_t s = 0x9e3779b97f4a7c15ull;
  for (int i = 0; i < N; i++) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; a[i] = s; s ^= s << 13; s ^= s >> 7; s ^= s << 17; b[i] = s | 1; }
  for (int i = 0; i < N; i++) {
    ref[6 * i + 0] = a[i] * b[i]; ref[6 * i + 1] = a[i] / b[i]; ref[6 * i + 2] = a[i] % (b[i] >> 33 | 1);
    ref[6 * i + 3] = (uint64_t)((int64_t)a[i] >> (b[i] & 63)); ref[6 * i + 4] = a[i] << (i & 63);
    ref[6 * i + 5] = (uint64_t)((__int128)(int64_t)a[i] * (int64_t)b[i] >> 64);
  }
  cl_kernel k = build("kernel void f(global const ulong *a, global const ulong *b, global ulong *r)"
                      "{ int i = get_global_id(0); ulong x = a[i], y = b[i];"
                      "  r[6*i] = x * y; r[6*i+1] = x / y; r[6*i+2] = x % ((y >> 33) | 1); r[6*i+3] = (ulong)((long)x >> (y & 63));"
                      "  r[6*i+4] = x << (i & 63); r[6*i+5] = (ulong)mul_hi((long)x, (long)y); }", "f");
  if (!k) return false;
  cl_mem A = buf(N * 8, a.data()), B = buf(N * 8, b.data()), R = buf(N * 48);
  clSetKernelArg(k, 0, sizeof A, &A); clSetKernelArg(k, 1, sizeof B, &B); clSetKernelArg(k, 2, sizeof R, &R);
  if (!run1(k, N) || !readback(R, r)) return false;
  return mismatches(r, ref) == 0;
}

static bool t_fp64() {
  if (!has_ext("cl_khr_fp64")) { std::printf("  (no cl_khr_fp64)\n"); return false; }
  const int N = 4096;
  std::vector<double> a(N), b(N), r(N * 5), ref(N * 5);
  // first half: smooth values; second half: random mantissas, exponents in [-300, 300]
  std::mt19937_64 rng(1234);
  for (int i = 0; i < N; i++) {
    if (i < N / 2) { a[i] = 1.0 + i / 3.0; b[i] = std::sqrt(2.0) * (i + 1) / 7.0; continue; }
    auto rnd = [&]() { return std::ldexp(1.0 + (rng() >> 12) * 0x1p-52, int(rng() % 601) - 300) * ((rng() & 1) ? -1 : 1); };
    a[i] = rnd(); b[i] = std::fabs(rnd());
  }
  for (int i = 0; i < N; i++) {
    ref[5 * i] = a[i] + b[i]; ref[5 * i + 1] = a[i] * b[i]; ref[5 * i + 2] = std::fma(a[i], b[i], -a[i]);
    ref[5 * i + 3] = a[i] / b[i]; ref[5 * i + 4] = std::sqrt(a[i]);
  }
  cl_kernel k = build("#pragma OPENCL EXTENSION cl_khr_fp64 : enable\n"
                      "kernel void f(global const double *a, global const double *b, global double *r)"
                      "{ int i = get_global_id(0); double x = a[i], y = b[i];"
                      "  r[5*i] = x + y; r[5*i+1] = x * y; r[5*i+2] = fma(x, y, -x); r[5*i+3] = x / y; r[5*i+4] = sqrt(x); }", "f");
  if (!k) return false;
  cl_mem A = buf(N * 8, a.data()), B = buf(N * 8, b.data()), R = buf(N * 40);
  clSetKernelArg(k, 0, sizeof A, &A); clSetKernelArg(k, 1, sizeof B, &B); clSetKernelArg(k, 2, sizeof R, &R);
  if (!run1(k, N) || !readback(R, r)) return false;
  static const char *op[5] = {"add", "mul", "fma", "div", "sqrt"};
  int bad[5] = {};
  // + - * fma / sqrt must be correctly rounded; a nan result only has to be a nan (sign and
  // payload are not specified by OpenCL)
  int shown = 0;
  for (int i = 0; i < N * 5; i++) {
    bool same = std::memcmp(&r[i], &ref[i], 8) == 0 || (std::isnan(r[i]) && std::isnan(ref[i]));
    if (same) continue;
    bad[i % 5]++;
    if (shown++ < 4) {
      uint64_t g, w; std::memcpy(&g, &r[i], 8); std::memcpy(&w, &ref[i], 8);
      std::printf("  %s(%a, %a): got 0x%016" PRIx64 " want 0x%016" PRIx64 "\n", op[i % 5], a[i / 5], b[i / 5], g, w);
    }
  }
  std::printf("  fp64 wrong per op:");
  for (int o = 0; o < 5; o++) std::printf(" %s=%d", op[o], bad[o]);
  std::printf(" (of %d each)\n", N);
  return bad[0] + bad[1] + bad[2] + bad[3] + bad[4] == 0;
}

static bool t_fp64fma() {  // is DF fma fused for every operand sign/order the lowering uses?
  if (!has_ext("cl_khr_fp64")) { std::printf("  (no cl_khr_fp64)\n"); return false; }
  const int N = 4096;
  std::vector<double> a(N), b(N), c(N), r(N * 4), ref(N * 4);
  std::mt19937_64 rng(99);
  auto rnd = [&]() { return std::ldexp(1.0 + (rng() >> 12) * 0x1p-52, int(rng() % 41) - 20); };
  for (int i = 0; i < N; i++) {
    a[i] = rnd(); b[i] = rnd(); c[i] = a[i] * b[i];  // c = rounded product, so fma(-a, b, c) is the tiny exact residual
    ref[4 * i] = std::fma(-a[i], b[i], c[i]); ref[4 * i + 1] = std::fma(a[i], -b[i], c[i]);
    ref[4 * i + 2] = std::fma(a[i], b[i], -c[i]); ref[4 * i + 3] = std::fma(ref[4 * i], 1.0 / b[i], a[i]);
  }
  cl_kernel k = build("#pragma OPENCL EXTENSION cl_khr_fp64 : enable\n"
                      "kernel void f(global const double *a, global const double *b, global const double *c, global double *r)"
                      "{ size_t i = get_global_id(0); double x = a[i], y = b[i], z = c[i];"
                      "  r[4*i] = fma(-x, y, z); r[4*i+1] = fma(x, -y, z); r[4*i+2] = fma(x, y, -z);"
                      "  r[4*i+3] = fma(r[4*i], 1.0 / y, x); }", "f");
  if (!k) return false;
  cl_mem A = buf(N * 8, a.data()), B = buf(N * 8, b.data()), C = buf(N * 8, c.data()), R = buf(N * 32);
  clSetKernelArg(k, 0, sizeof A, &A); clSetKernelArg(k, 1, sizeof B, &B); clSetKernelArg(k, 2, sizeof C, &C); clSetKernelArg(k, 3, sizeof R, &R);
  if (!run1(k, N) || !readback(R, r)) return false;
  int bad[4] = {};
  for (int i = 0; i < N * 4; i++) bad[i % 4] += std::memcmp(&r[i], &ref[i], 8) != 0;
  std::printf("  fma wrong: (-x)y+z=%d x(-y)+z=%d xy-z=%d e*rcp+x=%d (of %d)\n", bad[0], bad[1], bad[2], bad[3], N);
  return bad[0] + bad[1] + bad[2] == 0;
}

static bool t_bigbuf() {  // 256 MiB buffer, touch first/last pages and a stride
  const size_t BYTES = 256u << 20, N = BYTES / 4;
  cl_kernel k = build("kernel void f(global uint *p, ulong n)"
                      "{ size_t i = get_global_id(0) * 4093; if (i < n) p[i] = (uint)i * 2654435761u; if (get_global_id(0) == 0) p[n-1] = 0xfeedbeefu; }", "f");
  if (!k) return false;
  cl_mem P = buf(BYTES); if (!P) { std::printf("  alloc failed\n"); return false; }
  uint64_t n = N;
  clSetKernelArg(k, 0, sizeof P, &P); clSetKernelArg(k, 1, 8, &n);
  if (!run1(k, N / 4093 + 1)) return false;
  std::vector<uint32_t> v(N);
  if (!readback(P, v)) return false;
  int bad = 0;
  for (size_t i = 0; i < N; i += 4093) if (v[i] != (uint32_t)i * 2654435761u) bad++;
  if (v[N - 1] != 0xfeedbeefu) bad++;
  clReleaseMemObject(P);
  return bad == 0;
}

static bool t_two_buffers() {  // select between two global pointers per work-item
  const int N = 8192;
  std::vector<int> a(N), b(N), r(N), ref(N);
  for (int i = 0; i < N; i++) { a[i] = i; b[i] = -i; ref[i] = (i % 3) ? a[i] * 2 : b[i] * 3; }
  cl_kernel k = build("kernel void f(global int *a, global int *b, global int *r)"
                      "{ int i = get_global_id(0); global int *p = (i % 3) ? a : b; r[i] = p[i] * ((i % 3) ? 2 : 3); }", "f");
  if (!k) return false;
  cl_mem A = buf(N * 4, a.data()), B = buf(N * 4, b.data()), R = buf(N * 4);
  clSetKernelArg(k, 0, sizeof A, &A); clSetKernelArg(k, 1, sizeof B, &B); clSetKernelArg(k, 2, sizeof R, &R);
  if (!run1(k, N) || !readback(R, r)) return false;
  return mismatches(r, ref) == 0;
}

static bool t_subbuffer() {  // sub-buffer origin must be added to the address
  const int N = 4096;
  std::vector<int> a(N * 2, 7), r(N * 2);
  cl_mem A = buf(N * 8, a.data());
  cl_buffer_region reg = {(size_t)N * 4, (size_t)N * 4}; cl_int e;
  cl_mem S = clCreateSubBuffer(A, CL_MEM_READ_WRITE, CL_BUFFER_CREATE_TYPE_REGION, &reg, &e);
  CK(e);
  cl_kernel k = build("kernel void f(global int *s) { int i = get_global_id(0); s[i] = i; }", "f");
  if (!k) return false;
  clSetKernelArg(k, 0, sizeof S, &S);
  if (!run1(k, N) || !readback(A, r)) return false;
  int bad = 0; for (int i = 0; i < N; i++) { if (r[i] != 7) bad++; if (r[N + i] != i) bad++; }
  return bad == 0;
}

static bool t_image() {
  if (!dev_val<cl_bool>(CL_DEVICE_IMAGE_SUPPORT)) { std::printf("  (no image support)\n"); return false; }
  const int W = 97, H = 61;
  cl_image_format f = {CL_RGBA, CL_UNORM_INT8};
  cl_image_desc d = {}; d.image_type = CL_MEM_OBJECT_IMAGE2D; d.image_width = W; d.image_height = H;
  cl_int e;
  cl_mem I = clCreateImage(ctx, CL_MEM_READ_WRITE, &f, &d, nullptr, &e); CK(e);
  cl_mem O = clCreateImage(ctx, CL_MEM_READ_WRITE, &f, &d, nullptr, &e); CK(e);
  std::vector<uint8_t> src(W * H * 4), out(W * H * 4), ref(W * H * 4);
  for (int i = 0; i < W * H * 4; i++) src[i] = (uint8_t)(i * 13 + 5);
  for (int i = 0; i < W * H * 4; i++) ref[i] = (uint8_t)(255 - src[i]);
  size_t org[3] = {0, 0, 0}, reg[3] = {(size_t)W, (size_t)H, 1};
  CK(clEnqueueWriteImage(q, I, CL_TRUE, org, reg, 0, 0, src.data(), 0, nullptr, nullptr));
  cl_kernel k = build("kernel void f(read_only image2d_t i, write_only image2d_t o)"
                      "{ int2 c = (int2)(get_global_id(0), get_global_id(1)); float4 v = read_imagef(i, c);"
                      "  write_imagef(o, c, (float4)(1.0f) - v); }", "f");
  if (!k) return false;
  clSetKernelArg(k, 0, sizeof I, &I); clSetKernelArg(k, 1, sizeof O, &O);
  size_t g[2] = {(size_t)W, (size_t)H};
  CK(clEnqueueNDRangeKernel(q, k, 2, nullptr, g, nullptr, 0, nullptr, nullptr));
  CK(clEnqueueReadImage(q, O, CL_TRUE, org, reg, 0, 0, out.data(), 0, nullptr, nullptr));
  return mismatches(out, ref) == 0;
}

// cl_ext_float_atomics (fp32 add/min/max, global and local), built as cmpxchg loops on Haswell
// double -> float and double -> half conversions at the edges: out of float range, below the
// smallest float/half denormal, float denormals, NaN; every rounding mode for half.
static bool t_f64conv() {
  if (!has_ext("cl_khr_fp64")) { std::printf("  (no cl_khr_fp64)\n"); return false; }
  std::vector<double> a = {0x1.784f5cc348c06p+884, -0x1.a019e6e090aaap+919, 0x1.fffffep+127, 0x1.ffffffp+127,
                           0x1p+128, 0x1.f652d2efb8650p-957, -0x1.e49c75db3cb74p-738, 0x1p-149, 0x1p-150,
                           0x1.8p-150, 0x1p-127, 65504.0, 65520.0, 65519.99, 0x1p-24, 0x1p-25, 0x1.000001p-25,
                           1.0 / 3.0, -0.0, std::nan(""), 0x1p-160, -0x1p-160, 0x1.3p-140, -0x1.3p-140,
                           -0x1.fffff9p-127, 0x1.fffffffp-127, 0x1p-1074, -INFINITY, 0x1.fffffffffffffp+1023};
  const int N = (int)a.size();
  cl_kernel k = build("#pragma OPENCL EXTENSION cl_khr_fp64 : enable\n"
                      "kernel void f(global const double *a, global float *f, global half *h)"
                      "{ int i = get_global_id(0); double x = a[i]; f[i] = convert_float(x); f[N + i] = convert_float_rtz(x);"
                      "  f[2*N + i] = convert_float_rtp(x); f[3*N + i] = convert_float_rtn(x);"
                      "  vstore_half(x, i, h); vstore_half_rtz(x, N + i, h); vstore_half_rtp(x, 2*N + i, h); vstore_half_rtn(x, 3*N + i, h); }",
                      "f", ("-DN=" + std::to_string(N)).c_str());
  if (!k) return false;
  cl_mem A = buf(N * 8, a.data()), F = buf(N * 16), H = buf(N * 8);
  clSetKernelArg(k, 0, sizeof A, &A); clSetKernelArg(k, 1, sizeof F, &F); clSetKernelArg(k, 2, sizeof H, &H);
  std::vector<float> f(4 * N); std::vector<uint16_t> h(4 * N);
  if (!run1(k, N) || !readback(F, f) || !readback(H, h)) return false;
  // references: float by the host (round to nearest / toward zero), half by exact integer math
  auto f_rtz = [](double x) { float r = (float)x; if (std::fabs((double)r) > std::fabs(x)) r = std::nextafter(r, 0.0f); return r; };
  auto f_up = [](double x) { float r = (float)x; if (!std::isnan(x) && (double)r < x) r = std::nextafter(r, INFINITY); return r; };
  auto f_dn = [](double x) { float r = (float)x; if (!std::isnan(x) && (double)r > x) r = std::nextafter(r, -INFINITY); return r; };
  auto half_of = [](double x, int mode) -> uint16_t { // mode 0 rte, 1 rtz, 2 rtp, 3 rtn
    if (std::isnan(x)) return 0x7e00;
    uint16_t sg = std::signbit(x) ? 0x8000 : 0; double ax = std::fabs(x);
    bool neg = sg != 0;
    if (std::isinf(ax)) return sg | 0x7c00;
    int e; std::frexp(ax, &e);                    // ax = m * 2^e, m in [0.5, 1)
    int q = std::max(e - 11, -24);                // quantum exponent: 11 significant bits, denormals 2^-24
    double t = std::ldexp(ax, -q), fl = std::floor(t), fr = t - fl; uint64_t n = (uint64_t)fl;
    bool up = mode == 0 ? (fr > 0.5 || (fr == 0.5 && (n & 1))) : mode == 1 ? false : mode == 2 ? (!neg && fr > 0) : (neg && fr > 0);
    n += up; double v = std::ldexp((double)n, q);
    if (v > 65504.0) return sg | ((mode == 1 || (mode == 2 && neg) || (mode == 3 && !neg)) ? 0x7bff : 0x7c00);
    // encode v (exact in half)
    if (v == 0) return sg;
    int ve; std::frexp(v, &ve);
    if (ve - 1 < -14) return sg | (uint16_t)std::ldexp(v, 24);
    return sg | (uint16_t)(((ve - 1 + 15) << 10) | ((uint64_t)std::ldexp(v, 11 - ve) & 0x3ff));
  };
  static const char *mname[4] = {"rte", "rtz", "rtp", "rtn"};
  int bad = 0;
  for (int i = 0; i < N; i++) {
    float wf[4] = {(float)a[i], f_rtz(a[i]), f_up(a[i]), f_dn(a[i])};
    static const char *fm[4] = {"", "_rtz", "_rtp", "_rtn"};
    for (int m = 0; m < 4; m++) {
      float g = f[m * N + i];
      // float denormals are optional (no CL_FP_DENORM): a denormal result may also be a signed zero
      bool ftz_ok = std::fpclassify(wf[m]) == FP_SUBNORMAL && g == 0.0f && std::signbit(g) == std::signbit(wf[m]);
      if (!(std::memcmp(&g, &wf[m], 4) == 0 || (std::isnan(g) && std::isnan(wf[m])) || ftz_ok)) {
        bad++; std::printf("  float%s(%a) = %a want %a\n", fm[m], a[i], g, wf[m]);
      }
    }
    for (int m = 0; m < 4; m++) {
      uint16_t g = h[m * N + i], w = half_of(a[i], m);
      bool nan_ok = std::isnan(a[i]) && (g & 0x7c00) == 0x7c00 && (g & 0x3ff);
      if (g != w && !nan_ok) { bad++; std::printf("  half_%s(%a) = 0x%04x want 0x%04x\n", mname[m], a[i], g, w); }
    }
  }
  std::printf("  %d wrong of %d\n", bad, N * 8);
  return bad == 0;
}


// OpenCL-CTS conversions' vec3 kernel shape: vload3 of 8/16-bit data, widen, vstore3 to 32-bit.
static bool t_vec3conv() {
  bool ok = true;
  for (int N : {4096, 4097, 87382}) {  // the last work item takes the scalar tail (odd and even last items differ); 87382 = CTS 262144/3 (prime factor 43691: local size 2)
  struct T { const char *in, *out; int isz; } ts[] = {{"uchar", "uint", 1}, {"short", "int", 2}, {"ushort", "float", 2}, {"char", "int", 1}};
  for (auto &t : ts) {
    std::string src = std::string("kernel void f(global ") + t.in + " *src, global " + t.out + " *dest) {"
      " size_t i = get_global_id(0); if (i + 1 < get_global_size(0)) vstore3(convert_" + t.out + "3(vload3(i, src)), i, dest);"
      " else { " + t.in + "3 in; " + t.out + "3 o; if (0 == (i & 1)) in.y = src[3*i+1]; in.x = src[3*i]; o = convert_" + t.out + "3(in);"
      " dest[3*i] = o.x; if (0 == (i & 1)) dest[3*i+1] = o.y; } }";
    cl_kernel k = build(src.c_str(), "f", "");
    if (!k) return false;
    std::vector<uint8_t> in(3 * N * t.isz);
    for (size_t j = 0; j < in.size(); j++) in[j] = (uint8_t)(j * 2654435761u >> 13);
    std::vector<uint32_t> out(3 * N, 0xdeadbeef);
    cl_mem A = buf(in.size(), in.data()), B = buf(out.size() * 4, out.data());
    clSetKernelArg(k, 0, sizeof A, &A); clSetKernelArg(k, 1, sizeof B, &B);
    if (!run1(k, N) || !readback(B, out)) return false;
    int bad = 0, shown = 0;
    for (int j = 0; j < 3 * (N - 1) + 1; j++) {
      int64_t v = t.isz == 1 ? (t.in[0] == 'u' ? (int64_t)in[j] : (int64_t)(int8_t)in[j])
                             : (t.in[0] == 'u' ? (int64_t)((uint16_t *)in.data())[j] : (int64_t)((int16_t *)in.data())[j]);
      uint32_t w; if (t.out[0] == 'f') { float fv = (float)v; std::memcpy(&w, &fv, 4); } else w = (uint32_t)v;
      if (out[j] != w) { bad++; if (shown++ < 4) std::printf("  %s3->%s3 [%d] (item %d .%c) = 0x%08x want 0x%08x\n", t.in, t.out, j, j / 3, "xyz"[j % 3], out[j], w); }
    }
    // tail item: .x always, .y when the last item index is even
    int tail = 3 * (N - 1), tn = ((N - 1) & 1) ? 1 : 2;
    for (int j = tail + 1; j < tail + tn; j++) {
      int64_t v = t.isz == 1 ? (t.in[0] == 'u' ? (int64_t)in[j] : (int64_t)(int8_t)in[j])
                             : (t.in[0] == 'u' ? (int64_t)((uint16_t *)in.data())[j] : (int64_t)((int16_t *)in.data())[j]);
      uint32_t w; if (t.out[0] == 'f') { float fv = (float)v; std::memcpy(&w, &fv, 4); } else w = (uint32_t)v;
      if (out[j] != w) { bad++; std::printf("  %s3->%s3 tail [%d] = 0x%08x want 0x%08x\n", t.in, t.out, j, out[j], w); }
    }
    std::printf("  N=%d %s3 -> %s3: %d wrong of %d\n", N, t.in, t.out, bad, 3 * (N - 1) + tn);
    ok &= bad == 0;
  }
  }
  return ok;
}

// Which part of vec3conv loses data at N=87382: the input, the output, the dispatch, or the uploads?
static bool t_vec3race() {
  const char *src =
      "kernel void f(global uchar *src, global uint *dest) {"
      " size_t i = get_global_id(0); vstore3(convert_uint3(vload3(i, src)), i, dest); }"
      "kernel void g(global uchar *src, global uint *dest) { size_t i = get_global_id(0); dest[i] = src[i]; }"
      "kernel void h(global uint *src, global uint *dest) { size_t i = get_global_id(0); dest[i] = src[i]; }"
      "kernel void w(global uchar *src) { size_t i = get_global_id(0); src[i] = (uchar)(1 + (i * 2654435761u >> 13) % 255); }";
  cl_kernel kf = build(src, "f", ""), kg = build(src, "g", ""), kh = build(src, "h", ""), kw = build(src, "w", "");
  if (!kf || !kg || !kh || !kw) return false;
  bool ok = true;
  struct V { const char *name; int N; size_t local; bool upload_then_finish; bool scalar; int mode = 0; } vs[] = {
      {"dword copy 3N auto local (src as uint)", 87382, 0, false, true, 1},
      {"byte copy 3N auto local, src written by a kernel", 87382, 0, false, true, 2},
      {"byte copy 3N auto local, run twice", 87382, 0, false, true, 3},
      {"N=87382 auto local, COPY_HOST_PTR", 87382, 0, false, false},
      {"N=87382 auto local, WriteBuffer+Finish", 87382, 0, true, false},
      {"N=4096 local 2", 4096, 2, false, false},
      {"N=4096 local 64", 4096, 64, false, false},
      {"N=87382 local 2", 87382, 2, false, false},
      {"scalar 3N=262146 auto local", 87382, 0, false, true},
      {"scalar 3N=262146 local 2", 87382, 2, false, true},
  };
  for (auto &v : vs) {
    int N = v.N;
    std::vector<uint8_t> in(3 * N);
    for (size_t j = 0; j < in.size(); j++) in[j] = (uint8_t)(1 + ((uint32_t)j * 2654435761u >> 13) % 255);  // never 0; same as kernel w
    std::vector<uint32_t> out(3 * N, 0xdeadbeef);
    cl_mem A, B;
    if (v.upload_then_finish) {
      A = buf(in.size()); B = buf(out.size() * 4);
      CK(clEnqueueWriteBuffer(q, A, CL_TRUE, 0, in.size(), in.data(), 0, nullptr, nullptr));
      CK(clEnqueueWriteBuffer(q, B, CL_TRUE, 0, out.size() * 4, out.data(), 0, nullptr, nullptr));
      CK(clFinish(q));
    } else {
      A = buf(in.size(), in.data()); B = buf(out.size() * 4, out.data());
    }
    cl_kernel k = v.scalar ? kg : kf;
    if (v.mode == 1) {   /* dword copy: compare as uint against the bytes packed 4 per word */
      std::vector<uint32_t> inw(3 * N), outw(3 * N, 0xdeadbeef);
      for (int j = 0; j < 3 * N; j++) inw[j] = 1 + (uint32_t)(j * 2654435761u >> 7);
      cl_mem C = buf(inw.size() * 4, inw.data()), D = buf(outw.size() * 4, outw.data());
      clSetKernelArg(kh, 0, sizeof C, &C); clSetKernelArg(kh, 1, sizeof D, &D);
      if (!run1(kh, 3 * N, v.local) || !readback(D, outw)) return false;
      int bad = 0; for (int j = 0; j < 3 * N; j++) bad += outw[j] != inw[j];
      std::printf("  %-40s wrong %d\n", v.name, bad); ok &= bad == 0;
      clReleaseMemObject(C); clReleaseMemObject(D); clReleaseMemObject(A); clReleaseMemObject(B);
      continue;
    }
    if (v.mode == 2) {   /* overwrite the uploaded src on the GPU with the same values first */
      clSetKernelArg(kw, 0, sizeof A, &A);
      if (!run1(kw, 3 * N)) return false;
    }
    clSetKernelArg(k, 0, sizeof A, &A); clSetKernelArg(k, 1, sizeof B, &B);
    if (v.mode == 3 && !run1(k, v.scalar ? 3 * N : N, v.local)) return false;
    if (!run1(k, v.scalar ? 3 * N : N, v.local) || !readback(B, out)) return false;
    std::vector<uint8_t> back(in.size()); if (!readback(A, back)) return false;
    int zero = 0, beef = 0, other = 0, srcbad = 0;
    for (int j = 0; j < 3 * N; j++) {
      if (out[j] == in[j]) continue;
      if (out[j] == 0) zero++; else if (out[j] == 0xdeadbeef) beef++; else other++;
      if (zero + beef + other <= 3) std::printf("    [%d] item %d .%c = 0x%08x want 0x%02x\n", j, j / 3, "xyz"[j % 3], out[j], in[j]);
    }
    for (size_t j = 0; j < in.size(); j++) srcbad += back[j] != in[j];
    std::printf("  %-40s zero %d, untouched %d, other %d, src changed %d\n", v.name, zero, beef, other, srcbad);
    ok &= zero + beef + other + srcbad == 0;
    clReleaseMemObject(A); clReleaseMemObject(B);
  }
  return ok;
}

/* Gfx7 far loops (shared elk-gfx7-far-loop-pads) in a CL kernel: ~20K-instruction loop body with a divergent
 * trip count and CONTINUE.  Run with INTEL_SIMD_DEBUG=cs32 to force the SIMD32 build (pads at exec size 32). */
static bool t_farloop() {
  const int L = 5200;
  /* bottom-exit loop (only the back-jump is far), as in glprobe farloop */
  std::string src = "kernel void f(constant uint *u, global uint *o) { uint i = get_global_id(0); uint v = i * 2654435761u;\n"
                    " uint k = 0; do {\n";
  for (int j = 0; j < L; j++) src += "  v = (v << 1) ^ (v >> 3) ^ u[" + std::to_string(j % 8) + "];\n";
  src += "  k++;\n } while (k < 2u + (i & 1u));\n o[i] = v; }\n";
  cl_kernel k = build(src.c_str(), "f", "");
  if (!k) return false;
  uint32_t u[8];
  for (int j = 0; j < 8; j++) u[j] = (0x9e3779b9u * (j + 1)) ^ 0x7f4a7c15u;
  const int N = 1024;
  std::vector<uint32_t> o(N, 0xdeadbeefu);
  cl_mem U = buf(sizeof u, u), O = buf(N * 4, o.data());
  CK(clSetKernelArg(k, 0, sizeof U, &U)); CK(clSetKernelArg(k, 1, sizeof O, &O));
  if (!run1(k, N, 64) || !readback(O, o)) return false;
  int bad = 0;
  for (int i = 0; i < N; i++) {
    uint32_t v = (uint32_t)i * 2654435761u;
    for (uint32_t kk = 0; kk < 2u + (i & 1u); kk++)
      for (int j = 0; j < L; j++) v = (v << 1) ^ (v >> 3) ^ u[j % 8];
    if (o[i] != v) { if (bad < 4) std::printf("  [%d] got 0x%08x want 0x%08x\n", i, o[i], v); bad++; }
  }
  std::printf("  %d wrong of %d\n", bad, N);
  clReleaseMemObject(U); clReleaseMemObject(O);
  return bad == 0;
}

static bool t_generic() {  // OpenCL C 2.0/3.0 generic address space: one function on global, local, private
  // CL 3.0 devices keep CL_DEVICE_OPENCL_C_VERSION at the highest 1.x; OpenCL C 3.0 is listed only in
  // CL_DEVICE_OPENCL_C_ALL_VERSIONS (cl_name_version: version in bits 31:22 = major).
  { size_t sz = 0; clGetDeviceInfo(dev, 0x1066 /*CL_DEVICE_OPENCL_C_ALL_VERSIONS*/, 0, nullptr, &sz);
    struct nv { cl_uint version; char name[64]; };
    std::vector<nv> vs(sz / sizeof(nv)); bool c3 = false;
    if (sz) clGetDeviceInfo(dev, 0x1066, sz, vs.data(), nullptr);
    for (auto &v : vs) c3 |= (v.version >> 22) == 3;
    if (!c3) { std::printf("  no OpenCL C 3.0 in CL_DEVICE_OPENCL_C_ALL_VERSIONS\n"); return false; } }
  cl_bool gas = CL_FALSE; clGetDeviceInfo(dev, CL_DEVICE_GENERIC_ADDRESS_SPACE_SUPPORT, sizeof gas, &gas, nullptr);
  std::printf("  CL_DEVICE_GENERIC_ADDRESS_SPACE_SUPPORT=%d\n", (int)gas);
  if (!gas) return false;
  const int G = 4096, L = 64;
  // per item: [0] sum via generic over global, [1] over local, [2] over private, [3] runtime-selected
  // local/global pointer, [4] address-space query bits, [5] dynamic local arg through generic
  cl_kernel k = build(
      "int sum3(int *p) { return p[0] + p[1] * 2 + p[2] * 3; }\n"
      "void bump(int *p, int v) { *p += v; }\n"
      "int kind(int *p) { return (to_global(p) != NULL) | (to_local(p) != NULL) << 1 | (to_private(p) != NULL) << 2"
      "  | (p == NULL) << 3; }\n"
      "kernel void f(global int *g, global int *out, local int *dyn) {\n"
      "  local int s[64 * 3]; int priv[3]; int l = get_local_id(0), i = get_global_id(0);\n"
      "  for (int j = 0; j < 3; j++) { s[l * 3 + j] = g[i * 3 + j] + 1; priv[j] = g[i * 3 + j] + 2; }\n"
      "  dyn[l] = i * 5; barrier(CLK_LOCAL_MEM_FENCE);\n"
      "  int *pick = (i & 1) ? (int *)&s[l * 3] : (int *)&g[i * 3];\n"
      "  bump(&priv[1], 10); bump(&s[l * 3 + 2], 0);\n"
      "  out[i * 6 + 0] = sum3(&g[i * 3]); out[i * 6 + 1] = sum3(&s[l * 3]); out[i * 6 + 2] = sum3(priv);\n"
      "  out[i * 6 + 3] = sum3(pick);\n"
      "  int *nul = (i < 0) ? pick : NULL;\n"
      "  out[i * 6 + 4] = kind(&g[i]) | kind(&s[l]) << 4 | kind(priv) << 8 | kind(nul) << 12;\n"
      "  int *d = (int *)&dyn[(l + 1) % 64]; out[i * 6 + 5] = *d; }\n",
      "f", "-cl-std=CL3.0");
  if (!k) return false;
  std::vector<int> g(G * 3), out(G * 6), ref(G * 6);
  for (int i = 0; i < G * 3; i++) g[i] = i * 13 % 1000;
  for (int i = 0; i < G; i++) {
    int *a = &g[i * 3];
    auto s3 = [](int x, int y, int z) { return x + y * 2 + z * 3; };
    ref[i * 6 + 0] = s3(a[0], a[1], a[2]);
    ref[i * 6 + 1] = s3(a[0] + 1, a[1] + 1, a[2] + 1);
    ref[i * 6 + 2] = s3(a[0] + 2, a[1] + 12, a[2] + 2);
    ref[i * 6 + 3] = (i & 1) ? ref[i * 6 + 1] : ref[i * 6 + 0];
    ref[i * 6 + 4] = 1 | 2 << 4 | 4 << 8 | 8 << 12;
    int l = i % L; ref[i * 6 + 5] = (i - l + (l + 1) % L) * 5;
  }
  cl_mem Gb = buf(g.size() * 4, g.data()), O = buf(out.size() * 4);
  clSetKernelArg(k, 0, sizeof Gb, &Gb); clSetKernelArg(k, 1, sizeof O, &O); clSetKernelArg(k, 2, L * 4, nullptr);
  if (!run1(k, G, L) || !readback(O, out)) return false;
  int bad[6] = {};
  for (int i = 0; i < G * 6; i++) if (out[i] != ref[i]) { if (!bad[i % 6]) std::printf("  item %d field %d: %d want %d\n", i / 6, i % 6, out[i], ref[i]); bad[i % 6]++; }
  std::printf("  wrong: global %d local %d private %d picked %d kinds %d dynlocal %d\n", bad[0], bad[1], bad[2], bad[3], bad[4], bad[5]);
  return !(bad[0] | bad[1] | bad[2] | bad[3] | bad[4] | bad[5]);
}

static bool t_fatomics() {
  if (dev_str(CL_DEVICE_EXTENSIONS).find("cl_ext_float_atomics") == std::string::npos) {
    std::printf("  cl_ext_float_atomics not exposed\n"); return false;
  }
  const int N = 1 << 16;
  cl_kernel k = build(
      "kernel void f(global atomic_float *g) { local atomic_float lmin, lmax; uint i = get_global_id(0);"
      "  if (get_local_id(0) == 0) { atomic_init(&lmin, 1e30f); atomic_init(&lmax, -1e30f); }"
      "  work_group_barrier(CLK_LOCAL_MEM_FENCE);"
      "  float v = (float)((int)((i * 2654435761u) >> 20) - 2048);"
      "  atomic_fetch_add_explicit(&g[i & 3], (float)(i & 7) * 0.25f, memory_order_relaxed, memory_scope_device);"
      "  atomic_fetch_min_explicit(&g[4], v, memory_order_relaxed, memory_scope_device);"
      "  atomic_fetch_max_explicit(&g[5], v, memory_order_relaxed, memory_scope_device);"
      "  atomic_fetch_min_explicit(&lmin, v, memory_order_relaxed, memory_scope_work_group);"
      "  atomic_fetch_max_explicit(&lmax, v, memory_order_relaxed, memory_scope_work_group);"
      "  work_group_barrier(CLK_LOCAL_MEM_FENCE);"
      "  if (get_local_id(0) == 0) {"
      "    atomic_fetch_min_explicit(&g[6], atomic_load_explicit(&lmin, memory_order_relaxed, memory_scope_work_group), memory_order_relaxed, memory_scope_device);"
      "    atomic_fetch_max_explicit(&g[7], atomic_load_explicit(&lmax, memory_order_relaxed, memory_scope_work_group), memory_order_relaxed, memory_scope_device); } }",
      "f", "-cl-std=CL3.0");
  if (!k) return false;
  std::vector<float> g = {0, 0, 0, 0, 1e30f, -1e30f, 1e30f, -1e30f};
  cl_mem G = buf(g.size() * 4, g.data());
  clSetKernelArg(k, 0, sizeof G, &G);
  if (!run1(k, N, 128) || !readback(G, g)) return false;
  float rs[4] = {0, 0, 0, 0}, mn = 1e30f, mx = -1e30f;
  for (uint32_t i = 0; i < (uint32_t)N; i++) {
    rs[i & 3] += (float)(i & 7) * 0.25f; float v = (float)((int)((i * 2654435761u) >> 20) - 2048);
    mn = std::min(mn, v); mx = std::max(mx, v);
  }
  bool ok = g[0] == rs[0] && g[1] == rs[1] && g[2] == rs[2] && g[3] == rs[3] && g[4] == mn && g[5] == mx && g[6] == mn && g[7] == mx;
  std::printf("  sums %g %g %g %g (want %g %g %g %g) min %g max %g local %g %g (want %g %g)\n", g[0], g[1], g[2], g[3],
              rs[0], rs[1], rs[2], rs[3], g[4], g[5], g[6], g[7], mn, mx);
  return ok;
}

// Full-profile image counts: NR read images summed into NW write images in one kernel
// (beyond crocus's old 32-surface limit).  Each read image i holds the value i+1.
static bool t_manyimages() {
  if (!dev_val<cl_bool>(CL_DEVICE_IMAGE_SUPPORT)) { std::printf("  (no image support)\n"); return false; }
  const cl_uint maxr = dev_val<cl_uint>(CL_DEVICE_MAX_READ_IMAGE_ARGS), maxw = dev_val<cl_uint>(CL_DEVICE_MAX_WRITE_IMAGE_ARGS);
  const int NR = (int)std::min<cl_uint>(maxr, 128), NW = (int)std::min<cl_uint>(maxw, 64), W = 8;
  std::printf("  %d read + %d write images\n", NR, NW);
  std::string src = "kernel void f(";
  for (int i = 0; i < NR; i++) src += "read_only image1d_t r" + std::to_string(i) + ", ";
  for (int i = 0; i < NW; i++) src += "write_only image1d_t w" + std::to_string(i) + (i + 1 < NW ? ", " : "");
  src += ") { int x = get_global_id(0); uint s = 0;";
  for (int i = 0; i < NR; i++) src += " s += read_imageui(r" + std::to_string(i) + ", x).x;";
  for (int i = 0; i < NW; i++) src += " write_imageui(w" + std::to_string(i) + ", x, (uint4)(s * " + std::to_string(i + 1) + "u + x, 0, 0, 0));";
  src += " }";
  cl_image_format f = {CL_R, CL_UNSIGNED_INT32};
  cl_image_desc d = {}; d.image_type = CL_MEM_OBJECT_IMAGE1D; d.image_width = W;
  cl_int e;
  std::vector<cl_mem> R(NR), O(NW);
  for (int i = 0; i < NR; i++) {
    std::vector<uint32_t> v(W, (uint32_t)(i + 1));
    R[i] = clCreateImage(ctx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, &f, &d, v.data(), &e); CK(e);
  }
  for (int i = 0; i < NW; i++) { O[i] = clCreateImage(ctx, CL_MEM_WRITE_ONLY, &f, &d, nullptr, &e); CK(e); }
  cl_kernel k = build(src.c_str(), "f");
  if (!k) return false;
  for (int i = 0; i < NR; i++) CK(clSetKernelArg(k, i, sizeof(cl_mem), &R[i]));
  for (int i = 0; i < NW; i++) CK(clSetKernelArg(k, NR + i, sizeof(cl_mem), &O[i]));
  size_t g = W;
  CK(clEnqueueNDRangeKernel(q, k, 1, nullptr, &g, nullptr, 0, nullptr, nullptr));
  const uint32_t sum = (uint32_t)(NR * (NR + 1) / 2);
  int bad = 0;
  for (int i = 0; i < NW; i++) {
    std::vector<uint32_t> out(W);
    size_t org[3] = {0, 0, 0}, reg[3] = {(size_t)W, 1, 1};
    CK(clEnqueueReadImage(q, O[i], CL_TRUE, org, reg, 0, 0, out.data(), 0, nullptr, nullptr));
    for (int x = 0; x < W; x++)
      if (out[x] != sum * (uint32_t)(i + 1) + (uint32_t)x) {
        if (bad++ < 4) std::printf("  [w%d x %d] %u want %u\n", i, x, out[x], sum * (uint32_t)(i + 1) + (uint32_t)x);
      }
  }
  if (bad) std::printf("  %d texels wrong\n", bad);
  for (auto m : R) clReleaseMemObject(m);
  for (auto m : O) clReleaseMemObject(m);
  return bad == 0;
}

int main(int argc, char **argv) {
  cl_uint np = 0; clGetPlatformIDs(0, nullptr, &np);
  std::vector<cl_platform_id> ps(np); clGetPlatformIDs(np, ps.data(), nullptr);
  std::printf("platforms: %u\n", np);
  for (auto p : ps) {
    char n[256] = {}, v[256] = {}; clGetPlatformInfo(p, CL_PLATFORM_NAME, sizeof n, n, nullptr); clGetPlatformInfo(p, CL_PLATFORM_VERSION, sizeof v, v, nullptr);
    cl_uint nd = 0; clGetDeviceIDs(p, CL_DEVICE_TYPE_GPU, 0, nullptr, &nd);
    std::printf("platform %s | %s | %u GPU devices\n", n, v, nd);
    if (nd && !dev) clGetDeviceIDs(p, CL_DEVICE_TYPE_GPU, 1, &dev, nullptr);
  }
  if (!dev) { std::printf("RESULT no GPU device\n"); return 2; }
  std::printf("device %s | %s | %s | C %s\n", dev_str(CL_DEVICE_NAME).c_str(), dev_str(CL_DEVICE_VERSION).c_str(),
              dev_str(CL_DEVICE_PROFILE).c_str(), dev_str(CL_DEVICE_OPENCL_C_VERSION).c_str());
  std::printf("address bits %u, global %" PRIu64 " MiB, max alloc %" PRIu64 " MiB, CUs %u, clock %u MHz, wg %zu, local %" PRIu64 " KiB, images %d\n",
              dev_val<cl_uint>(CL_DEVICE_ADDRESS_BITS), dev_val<cl_ulong>(CL_DEVICE_GLOBAL_MEM_SIZE) >> 20,
              dev_val<cl_ulong>(CL_DEVICE_MAX_MEM_ALLOC_SIZE) >> 20, dev_val<cl_uint>(CL_DEVICE_MAX_COMPUTE_UNITS),
              dev_val<cl_uint>(CL_DEVICE_MAX_CLOCK_FREQUENCY), dev_val<size_t>(CL_DEVICE_MAX_WORK_GROUP_SIZE),
              dev_val<cl_ulong>(CL_DEVICE_LOCAL_MEM_SIZE) >> 10, (int)dev_val<cl_bool>(CL_DEVICE_IMAGE_SUPPORT));
  std::printf("images: samplers %u, read %u, write %u, rw %u, 2d %zu, 3d %zu, array %zu, buffer %zu, params %zu, printf %zu\n",
              dev_val<cl_uint>(CL_DEVICE_MAX_SAMPLERS), dev_val<cl_uint>(CL_DEVICE_MAX_READ_IMAGE_ARGS),
              dev_val<cl_uint>(CL_DEVICE_MAX_WRITE_IMAGE_ARGS), dev_val<cl_uint>(CL_DEVICE_MAX_READ_WRITE_IMAGE_ARGS),
              dev_val<size_t>(CL_DEVICE_IMAGE2D_MAX_WIDTH), dev_val<size_t>(CL_DEVICE_IMAGE3D_MAX_WIDTH),
              dev_val<size_t>(CL_DEVICE_IMAGE_MAX_ARRAY_SIZE), dev_val<size_t>(CL_DEVICE_IMAGE_MAX_BUFFER_SIZE),
              dev_val<size_t>(CL_DEVICE_MAX_PARAMETER_SIZE), dev_val<size_t>(CL_DEVICE_PRINTF_BUFFER_SIZE));
  std::printf("extensions: %s\n", dev_str(CL_DEVICE_EXTENSIONS).c_str());
  {
    size_t n = 0; std::string feats;
    if (clGetDeviceInfo(dev, 0x106F /* CL_DEVICE_OPENCL_C_FEATURES */, 0, nullptr, &n) == CL_SUCCESS && n) {
      std::vector<cl_name_version> v(n / sizeof(cl_name_version));
      clGetDeviceInfo(dev, 0x106F, n, v.data(), nullptr);
      for (auto &f : v) { feats += f.name; feats += ' '; }
    }
    std::printf("OpenCL C features: %s\n", feats.empty() ? "(none)" : feats.c_str());
  }
  cl_int e;
  ctx = clCreateContext(nullptr, 1, &dev, nullptr, nullptr, &e);
  q = clCreateCommandQueueWithProperties(ctx, dev, nullptr, &e);
  struct T { const char *n; std::function<bool()> f; } ts[] = {
      {"vadd", t_vadd}, {"bytes", t_bytes}, {"vload3", t_vload}, {"atomics", t_atomics}, {"local", t_local},
      {"two_buffers", t_two_buffers}, {"subbuffer", t_subbuffer}, {"int64", t_int64}, {"fp64", t_fp64}, {"fp64fma", t_fp64fma},
      {"bigbuf", t_bigbuf}, {"image", t_image}, {"manyimages", t_manyimages}, {"fatomics", t_fatomics}, {"f64conv", t_f64conv}, {"vec3conv", t_vec3conv}, {"vec3race", t_vec3race}, {"generic", t_generic}, {"farloop", t_farloop}};
  int run = 0;
  for (auto &t : ts) {
    bool want = argc < 2;
    for (int i = 1; i < argc; i++) want |= !std::strcmp(argv[i], t.n);
    if (!want) continue;
    run++;
    std::fflush(stdout);
    bool ok = t.f();
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", t.n);
    if (!ok) failures++;
    std::fflush(stdout);
  }
  std::printf("RESULT %d/%d passed\n", run - failures, run);
  return failures ? 1 : 0;
}

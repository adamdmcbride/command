// interop: OpenCL <-> OpenGL sharing on one device (cl_khr_gl_sharing over EGL, zero copy).
// LIBS: -ldl -lOpenCL
// A GL buffer and a GL RGBA8 texture are created in a surfaceless EGL GL 4.6 context, wrapped
// as OpenCL memory objects, written by a kernel between acquire/release, and read back in GL.
// One PASS/FAIL line per test and a RESULT line.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <CL/cl_gl.h>
#include <dlfcn.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#define GLF(X)                                                                                     \
  X(PFNGLGETSTRINGPROC, glGetString) X(PFNGLCREATEBUFFERSPROC, glCreateBuffers)                    \
  X(PFNGLNAMEDBUFFERSTORAGEPROC, glNamedBufferStorage) X(PFNGLGETNAMEDBUFFERSUBDATAPROC, glGetNamedBufferSubData) \
  X(PFNGLCREATETEXTURESPROC, glCreateTextures) X(PFNGLTEXTURESTORAGE2DPROC, glTextureStorage2D)    \
  X(PFNGLGETTEXTUREIMAGEPROC, glGetTextureImage) X(PFNGLFINISHPROC, glFinish)                      \
  X(PFNGLGETERRORPROC, glGetError)
#define DECL(T, n) static T n;
GLF(DECL)

static cl_context ctx;
static cl_command_queue q;
static cl_device_id dev;

static cl_kernel build(const char *src, const char *name) {
  cl_int e;
  cl_program p = clCreateProgramWithSource(ctx, 1, &src, nullptr, &e);
  if (e || clBuildProgram(p, 1, &dev, "", nullptr, nullptr)) { std::printf("  build failed\n"); return nullptr; }
  cl_kernel k = clCreateKernel(p, name, &e);
  clReleaseProgram(p);
  return e ? nullptr : k;
}

static bool t_buffer() {
  const int N = 1 << 16;
  GLuint b; glCreateBuffers(1, &b);
  std::vector<uint32_t> init(N, 0xdeadbeefu);
  glNamedBufferStorage(b, N * 4, init.data(), GL_DYNAMIC_STORAGE_BIT);
  glFinish();
  cl_int e;
  cl_mem m = clCreateFromGLBuffer(ctx, CL_MEM_READ_WRITE, b, &e);
  if (e) { std::printf("  clCreateFromGLBuffer %d\n", e); return false; }
  cl_kernel k = build("kernel void f(global uint *x) { uint i = get_global_id(0); x[i] = x[i] ^ (i * 2654435761u); }", "f");
  if (!k) return false;
  clSetKernelArg(k, 0, sizeof m, &m);
  size_t g = N;
  if ((e = clEnqueueAcquireGLObjects(q, 1, &m, 0, nullptr, nullptr)) ||
      (e = clEnqueueNDRangeKernel(q, k, 1, nullptr, &g, nullptr, 0, nullptr, nullptr)) ||
      (e = clEnqueueReleaseGLObjects(q, 1, &m, 0, nullptr, nullptr)) || (e = clFinish(q))) {
    std::printf("  CL error %d\n", e); return false;
  }
  std::vector<uint32_t> out(N);
  glGetNamedBufferSubData(b, 0, N * 4, out.data());
  int bad = 0;
  for (uint32_t i = 0; i < (uint32_t)N; i++) bad += out[i] != (0xdeadbeefu ^ (i * 2654435761u));
  if (bad) std::printf("  %d of %d words wrong (first %08x)\n", bad, N, out[0]);
  clReleaseMemObject(m); clReleaseKernel(k);
  return bad == 0;
}

static bool t_texture() {
  const int W = 61, H = 37;
  GLuint t; glCreateTextures(GL_TEXTURE_2D, 1, &t); glTextureStorage2D(t, 1, GL_RGBA8, W, H);
  glFinish();
  cl_int e;
  cl_mem m = clCreateFromGLTexture(ctx, CL_MEM_WRITE_ONLY, GL_TEXTURE_2D, 0, t, &e);
  if (e) { std::printf("  clCreateFromGLTexture %d\n", e); return false; }
  // RGBA8 unorm: exact n/255 values round-trip
  cl_kernel k = build("kernel void f(write_only image2d_t o) { int x = get_global_id(0), y = get_global_id(1);"
            " write_imagef(o, (int2)(x, y), (float4)(x, y, x ^ y, 255) / 255.0f); }", "f");
  if (!k) return false;
  clSetKernelArg(k, 0, sizeof m, &m);
  size_t g[2] = {(size_t)W, (size_t)H};
  if ((e = clEnqueueAcquireGLObjects(q, 1, &m, 0, nullptr, nullptr)) ||
      (e = clEnqueueNDRangeKernel(q, k, 2, nullptr, g, nullptr, 0, nullptr, nullptr)) ||
      (e = clEnqueueReleaseGLObjects(q, 1, &m, 0, nullptr, nullptr)) || (e = clFinish(q))) {
    std::printf("  CL error %d\n", e); return false;
  }
  std::vector<uint8_t> out(W * H * 4);
  glGetTextureImage(t, 0, GL_RGBA, GL_UNSIGNED_BYTE, out.size(), out.data());
  int bad = 0;
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      const uint8_t *p = &out[(y * W + x) * 4];
      bad += p[0] != x || p[1] != y || p[2] != (x ^ y) || p[3] != 255;
    }
  if (bad) std::printf("  %d of %d texels wrong (first %u %u %u %u)\n", bad, W * H, out[0], out[1], out[2], out[3]);
  clReleaseMemObject(m); clReleaseKernel(k);
  return bad == 0;
}

int main(int argc, char **argv) {
  void *egl = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
  if (!egl) { std::printf("RESULT no libEGL\n"); return 2; }
  auto gpa = (PFNEGLGETPROCADDRESSPROC)dlsym(egl, "eglGetProcAddress");
  auto getPlatformDisplay = (PFNEGLGETPLATFORMDISPLAYEXTPROC)gpa("eglGetPlatformDisplayEXT");
  auto eglInit = (PFNEGLINITIALIZEPROC)gpa("eglInitialize");
  auto eglBind = (PFNEGLBINDAPIPROC)gpa("eglBindAPI");
  auto eglCtx = (PFNEGLCREATECONTEXTPROC)gpa("eglCreateContext");
  auto eglCur = (PFNEGLMAKECURRENTPROC)gpa("eglMakeCurrent");
  EGLDisplay d = getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  EGLint maj, min;
  if (!d || !eglInit(d, &maj, &min)) { std::printf("RESULT no EGL display\n"); return 2; }
  eglBind(EGL_OPENGL_API);
  EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6,
                   EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
  EGLContext c = eglCtx(d, nullptr, EGL_NO_CONTEXT, attr);
  if (!c || !eglCur(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { std::printf("RESULT no GL 4.6 context\n"); return 2; }
#define LOAD(T, n) n = (T)gpa(#n);
  GLF(LOAD)
  std::printf("GL %s | %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));

  cl_platform_id plat = nullptr; cl_uint np = 0;
  clGetPlatformIDs(1, &plat, &np);
  if (!np || clGetDeviceIDs(plat, CL_DEVICE_TYPE_GPU, 1, &dev, nullptr)) { std::printf("RESULT no CL GPU\n"); return 2; }
  size_t n = 0; clGetDeviceInfo(dev, CL_DEVICE_EXTENSIONS, 0, nullptr, &n);
  std::string exts(n, '\0'); clGetDeviceInfo(dev, CL_DEVICE_EXTENSIONS, n, exts.data(), nullptr);
  std::printf("cl_khr_gl_sharing %s\n", exts.find("cl_khr_gl_sharing") != std::string::npos ? "yes" : "no");
  cl_context_properties props[] = {CL_GL_CONTEXT_KHR, (cl_context_properties)c, CL_EGL_DISPLAY_KHR,
                                   (cl_context_properties)d, CL_CONTEXT_PLATFORM, (cl_context_properties)plat, 0};
  cl_int e;
  ctx = clCreateContext(props, 1, &dev, nullptr, nullptr, &e);
  if (e) { std::printf("RESULT clCreateContext with GL context: %d\n", e); return 1; }
  q = clCreateCommandQueueWithProperties(ctx, dev, nullptr, &e);
  struct T { const char *n; bool (*f)(); } ts[] = {{"gl_buffer", t_buffer}, {"gl_texture", t_texture}};
  int run = 0, fail = 0;
  for (auto &t : ts) {
    bool want = argc < 2;
    for (int i = 1; i < argc; i++) want |= !std::strcmp(argv[i], t.n);
    if (!want) continue;
    run++;
    bool ok = t.f();
    for (GLenum ge; (ge = glGetError()) != GL_NO_ERROR;) { std::printf("  GL error 0x%x\n", ge); ok = false; }
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", t.n); std::fflush(stdout);
    fail += !ok;
  }
  std::printf("RESULT %d/%d passed\n", run - fail, run);
  return fail ? 1 : 0;
}

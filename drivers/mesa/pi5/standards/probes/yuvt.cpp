// SPDX-License-Identifier: MIT
// GL_EXT_YUV_target probe for V3D 7.1 (yuv_target.cpp). Builds an NV12 image from one linear
// GBM buffer (luma rows, then chroma rows), fills it from the CPU through the dma-buf, then:
//   sample   - __samplerExternal2DY2YEXT returns the raw Y, U, V (chroma nearest-upsampled)
//   render   - a layout(yuv) shader writes per-pixel Y, U, V; luma must match exactly and each
//              chroma texel must be the average of its 2x2 block (+-1): the per-plane chroma pass
//              shades one 4x sample per luma pixel and the store resolve averages them. With
//              YUVT_CHROMA=centre (driver run with V3D_YUV_CHROMA=centre) the chroma is the shader's
//              value at the block centre (luma pixel 2x+1, 2y+1) instead
//   depth    - the same with a depth buffer attached: the full-resolution shadow path (2x2 average)
//   partial  - a scissored draw over the left half keeps the right half
//   clear    - glClear with a YUV colour
//   readback - sampling right after rendering, in the same context, without a flush
//   flush    - a glFlush between two partial draws
//   other-*  - a second, unshared context imports the same dma-buf and samples it after the first
//              context renders and then only flushes, or creates an EGL fence that the second waits on
//              (eglWaitSyncKHR) - the resolve must have happened by then
//   invalidated - after glInvalidateFramebuffer the chroma isn't reloaded (timed only)
// Each check compares every texel with a CPU model and prints mismatches. Then timings at 1920x1080
// and 3840x2160: the yuv target (with and without a flush per frame), the two-pass way of making
// NV12 without the extension (R8 full + RG8 half-size targets), and RGBA8. Prints "RESULT yuvt fail=N".
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <gbm.h>
#include <libdrm/drm_fourcc.h>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x egl=%x\n",__LINE__,#x,glGetError(),eglGetError());exit(2);}}while(0)

static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC imageTarget;
static PFNEGLCREATEIMAGEKHRPROC createImage;
static PFNEGLDESTROYIMAGEKHRPROC destroyImage;
static EGLDisplay dpy;
static int fails = 0;

static GLuint sh(GLenum t, const std::string &s) {
  GLuint o = glCreateShader(t); const char *p = s.c_str(); glShaderSource(o, 1, &p, nullptr); glCompileShader(o);
  GLint k; glGetShaderiv(o, GL_COMPILE_STATUS, &k);
  if (!k) { char l[4096]; glGetShaderInfoLog(o, 4096, nullptr, l); fprintf(stderr, "compile:\n%s\n%s\n", s.c_str(), l); exit(3); }
  return o;
}
static GLuint prog(const std::string &fs) {
  static const char *vs = "#version 300 es\nvoid main(){vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1)*4.0-1.0;gl_Position=vec4(p,0,1);}\n";
  GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, vs)); glAttachShader(p, sh(GL_FRAGMENT_SHADER, fs)); glLinkProgram(p);
  GLint k; glGetProgramiv(p, GL_LINK_STATUS, &k);
  if (!k) { char l[4096]; glGetProgramInfoLog(p, 4096, nullptr, l); fprintf(stderr, "link: %s\n", l); exit(3); }
  return p;
}

// One NV12 image in one linear buffer.
struct Nv12 {
  int w, h, fd; uint32_t stride; gbm_bo *bo; uint8_t *map; size_t size; EGLImageKHR img; GLuint tex, fbo;
  uint8_t &Y(int x, int y) { return map[y * stride + x]; }
  uint8_t &U(int x, int y) { return map[h * stride + y * stride + 2 * x]; }
  uint8_t &V(int x, int y) { return map[h * stride + y * stride + 2 * x + 1]; }
  void sync(bool start, bool write) {
    dma_buf_sync s = {}; s.flags = (start ? DMA_BUF_SYNC_START : DMA_BUF_SYNC_END) | (write ? DMA_BUF_SYNC_RW : DMA_BUF_SYNC_READ);
    ioctl(fd, DMA_BUF_IOCTL_SYNC, &s);
  }
};
static Nv12 make(gbm_device *g, int w, int h) {
  Nv12 n = {}; n.w = w; n.h = h;
  n.bo = gbm_bo_create(g, w, h * 3 / 2, GBM_FORMAT_R8, GBM_BO_USE_LINEAR | GBM_BO_USE_RENDERING); CHECK(n.bo);
  n.stride = gbm_bo_get_stride(n.bo); n.fd = gbm_bo_get_fd(n.bo); CHECK(n.fd >= 0);
  n.size = (size_t)n.stride * h * 3 / 2;
  n.map = (uint8_t *)mmap(nullptr, n.size, PROT_READ | PROT_WRITE, MAP_SHARED, n.fd, 0); CHECK(n.map != MAP_FAILED);
  const EGLint at[] = {EGL_WIDTH, w, EGL_HEIGHT, h, EGL_LINUX_DRM_FOURCC_EXT, DRM_FORMAT_NV12,
    EGL_DMA_BUF_PLANE0_FD_EXT, n.fd, EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0, EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)n.stride,
    EGL_DMA_BUF_PLANE1_FD_EXT, n.fd, EGL_DMA_BUF_PLANE1_OFFSET_EXT, (EGLint)(n.stride * h), EGL_DMA_BUF_PLANE1_PITCH_EXT, (EGLint)n.stride,
    EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, 0, EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, 0,
    EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT, 0, EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT, 0, EGL_NONE};
  n.img = createImage(dpy, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, at); CHECK(n.img);
  glGenTextures(1, &n.tex); glBindTexture(GL_TEXTURE_EXTERNAL_OES, n.tex); imageTarget(GL_TEXTURE_EXTERNAL_OES, n.img);
  glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  CHECK(glGetError() == 0);
  glGenFramebuffers(1, &n.fbo); glBindFramebuffer(GL_FRAMEBUFFER, n.fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_EXTERNAL_OES, n.tex, 0);
  return n;
}

// CPU model of the image.
struct Model { int w, h; std::vector<int> y, u, v; };
static Model model(int w, int h) { Model m{w, h, std::vector<int>(w * h), std::vector<int>(w * h / 4), std::vector<int>(w * h / 4)}; return m; }
static void put(Nv12 &n, const Model &m) {
  n.sync(true, true);
  for (int y = 0; y < m.h; y++) for (int x = 0; x < m.w; x++) n.Y(x, y) = m.y[y * m.w + x];
  for (int y = 0; y < m.h / 2; y++) for (int x = 0; x < m.w / 2; x++) { n.U(x, y) = m.u[y * m.w / 2 + x]; n.V(x, y) = m.v[y * m.w / 2 + x]; }
  n.sync(false, true);
}
static int compare(const char *name, Nv12 &n, const Model &m) {
  n.sync(true, false);
  int bad = 0, shown = 0;
  for (int y = 0; y < m.h; y++) for (int x = 0; x < m.w; x++) {
    int got = n.Y(x, y), want = m.y[y * m.w + x];
    if (std::abs(got - want) > 1) { bad++; if (shown++ < 4) printf("  %s Y(%d,%d)=%d want %d\n", name, x, y, got, want); }
  }
  for (int y = 0; y < m.h / 2; y++) for (int x = 0; x < m.w / 2; x++) {
    int gu = n.U(x, y), gv = n.V(x, y), wu = m.u[y * m.w / 2 + x], wv = m.v[y * m.w / 2 + x];
    if (std::abs(gu - wu) > 1 || std::abs(gv - wv) > 1) { bad++; if (shown++ < 8) printf("  %s UV(%d,%d)=%d,%d want %d,%d\n", name, x, y, gu, gv, wu, wv); }
  }
  n.sync(false, false);
  printf("%s mismatches=%d %s\n", name, bad, bad ? "FAIL" : "PASS");
  if (bad) fails++;
  return bad;
}

// Per-pixel values a shader can compute exactly: integer patterns / 255.
static int fy(int x, int y, int k) { return (x * 3 + y * 5 + k) & 255; }
static int fu(int x, int y, int k) { return (x * 7 + y * 2 + 3 * k) & 255; }
static int fv(int x, int y, int k) { return (x * 2 + y * 9 + 5 * k + 17) & 255; }
static const char *yuv_fs =
  "#version 300 es\n#extension GL_EXT_YUV_target : require\nprecision highp float; precision highp int;\n"
  "uniform int k; layout(yuv) out vec4 c;\n"
  "void main(){ ivec2 p=ivec2(gl_FragCoord.xy);\n"
  "  c=vec4(float((p.x*3+p.y*5+k)&255),float((p.x*7+p.y*2+3*k)&255),float((p.x*2+p.y*9+5*k+17)&255),255.0)/255.0; }\n";
// Expected effect of a draw with pattern k over [x0,x1) on the model. avg: the chroma is the 2x2
// average, else the value at the block centre (YUVT_CHROMA=centre).
static const bool centre_model = getenv("YUVT_CHROMA") && !strcmp(getenv("YUVT_CHROMA"), "centre");
static void draw_model(Model &m, int k, int x0, int x1, bool avg = !centre_model) {
  for (int y = 0; y < m.h; y++) for (int x = x0; x < x1; x++) m.y[y * m.w + x] = fy(x, y, k);
  for (int y = 0; y < m.h / 2; y++) for (int x = x0 / 2; x < x1 / 2; x++) {
    if (!avg) { m.u[y * m.w / 2 + x] = fu(2 * x + 1, 2 * y + 1, k); m.v[y * m.w / 2 + x] = fv(2 * x + 1, 2 * y + 1, k); continue; }
    int su = 0, sv = 0;
    for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) { su += fu(2 * x + i, 2 * y + j, k); sv += fv(2 * x + i, 2 * y + j, k); }
    m.u[y * m.w / 2 + x] = (su + 2) / 4; m.v[y * m.w / 2 + x] = (sv + 2) / 4;
  }
}

int main() {
  int rfd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC); CHECK(rfd >= 0);
  gbm_device *g = gbm_create_device(rfd); CHECK(g);
  dpy = eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, g, nullptr); CHECK(dpy && eglInitialize(dpy, nullptr, nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 0, EGL_NONE};
  EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); CHECK(ctx && eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx));
  imageTarget = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
  createImage = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
  destroyImage = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
  const char *ext = (const char *)glGetString(GL_EXTENSIONS);
  bool have = strstr(ext, "GL_EXT_YUV_target") != nullptr;
  printf("renderer=%s GL_EXT_YUV_target=%d\n", (const char *)glGetString(GL_RENDERER), have);

  const int W = 256, H = 128;
  Nv12 n = make(g, W, H);
  Model m = model(W, H);
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) m.y[y * W + x] = (x * 7 + y * 3) & 255;
  for (int y = 0; y < H / 2; y++) for (int x = 0; x < W / 2; x++) { m.u[y * W / 2 + x] = (x * 5 + y * 11 + 40) & 255; m.v[y * W / 2 + x] = (x * 13 + y) & 255; }
  put(n, m);

  // A sampling program (raw YUV into RGBA8) and its target.
  GLuint rgba, rfbo; glGenTextures(1, &rgba); glBindTexture(GL_TEXTURE_2D, rgba); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
  glGenFramebuffers(1, &rfbo); glBindFramebuffer(GL_FRAMEBUFFER, rfbo); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rgba, 0);
  GLuint ps = 0;
  auto sample_check = [&](const char *name) {
    glBindFramebuffer(GL_FRAMEBUFFER, rfbo); glViewport(0, 0, W, H); glUseProgram(ps);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_EXTERNAL_OES, n.tex); glDrawArrays(GL_TRIANGLES, 0, 3);
    std::vector<uint8_t> px(W * H * 4); glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    int bad = 0, shown = 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
      const uint8_t *p = &px[(y * W + x) * 4];
      int wy = m.y[y * W + x], wu = m.u[(y / 2) * W / 2 + x / 2], wv = m.v[(y / 2) * W / 2 + x / 2];
      if (std::abs(p[0] - wy) > 1 || std::abs(p[1] - wu) > 1 || std::abs(p[2] - wv) > 1) {
        bad++; if (shown++ < 4) printf("  %s (%d,%d)=%d,%d,%d want %d,%d,%d\n", name, x, y, p[0], p[1], p[2], wy, wu, wv); }
    }
    printf("%s mismatches=%d %s\n", name, bad, bad ? "FAIL" : "PASS"); if (bad) fails++;
  };
  if (have) {
    ps = prog("#version 300 es\n#extension GL_EXT_YUV_target : require\nprecision highp float;\n"
              "uniform __samplerExternal2DY2YEXT s; out vec4 c;\n"
              "void main(){ c=texture(s, gl_FragCoord.xy/vec2(textureSize(s,0))); }\n");
    sample_check("sample");
  } else {
    printf("GL_EXT_YUV_target not exposed: render checks skipped\n"); fails++;
  }

  if (have) {
    glBindFramebuffer(GL_FRAMEBUFFER, n.fbo);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    printf("fbo status=0x%x %s\n", st, st == GL_FRAMEBUFFER_COMPLETE ? "PASS" : "FAIL");
    if (st != GL_FRAMEBUFFER_COMPLETE) fails++;
    GLuint py = prog(yuv_fs); GLint uk = glGetUniformLocation(py, "k");
    auto draw = [&](int k, int x0, int x1) {
      glBindFramebuffer(GL_FRAMEBUFFER, n.fbo); glViewport(0, 0, W, H); glUseProgram(py); glUniform1i(uk, k);
      if (x0 || x1 != W) { glEnable(GL_SCISSOR_TEST); glScissor(x0, 0, x1 - x0, H); }
      glDrawArrays(GL_TRIANGLES, 0, 3); glDisable(GL_SCISSOR_TEST);
      draw_model(m, k, x0, x1);
    };
    draw(1, 0, W); glFinish(); compare("render", n, m);
    draw(2, 0, W / 2); glFinish(); compare("partial", n, m);
    // Clear: Y=64 U=128 V=191.
    glBindFramebuffer(GL_FRAMEBUFFER, n.fbo); glClearColor(64 / 255.f, 128 / 255.f, 191 / 255.f, 1.f); glClear(GL_COLOR_BUFFER_BIT);
    std::fill(m.y.begin(), m.y.end(), 64); std::fill(m.u.begin(), m.u.end(), 128); std::fill(m.v.begin(), m.v.end(), 191);
    glFinish(); compare("clear", n, m);
    // Render, then sample in the same context with no flush in between.
    draw(3, 0, W); sample_check("readback"); glFinish(); compare("readback-image", n, m);
    // Partial draws either side of a flush.
    draw(4, 0, W / 2); glFlush(); draw(5, W / 2, W); glFinish(); compare("flush", n, m);
    // CPU writes between GL uses are picked up (the chroma shadow reloads after a sync point).
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) m.y[y * W + x] = (x + y) & 255;
    std::fill(m.u.begin(), m.u.end(), 90); std::fill(m.v.begin(), m.v.end(), 200);
    put(n, m); draw(6, 0, W / 4); glFinish(); compare("cpu-then-partial", n, m);
    // A depth buffer moves rendering to the full-resolution shadow (2x2 average resolve).
    GLuint rb; glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, W, H);
    glBindFramebuffer(GL_FRAMEBUFFER, n.fbo); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rb);
    GLenum dst = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (dst != GL_FRAMEBUFFER_COMPLETE) { printf("depth fbo status=0x%x FAIL\n", dst); fails++; }
    else {
      glViewport(0, 0, W, H); glUseProgram(py); glUniform1i(uk, 7); glDrawArrays(GL_TRIANGLES, 0, 3);
      draw_model(m, 7, 0, W, true); glFinish(); compare("depth", n, m);
    }
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0); glDeleteRenderbuffers(1, &rb);
  }

  // A second context that doesn't share objects samples the same buffer through its own import.
  if (have) {
    EGLContext ctx2 = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); CHECK(ctx2);
    auto fenceCreate = (PFNEGLCREATESYNCKHRPROC)eglGetProcAddress("eglCreateSyncKHR");
    auto fenceWait = (PFNEGLWAITSYNCKHRPROC)eglGetProcAddress("eglWaitSyncKHR");
    auto fenceDestroy = (PFNEGLDESTROYSYNCKHRPROC)eglGetProcAddress("eglDestroySyncKHR");
    CHECK(eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx2));
    const EGLint at[] = {EGL_WIDTH, W, EGL_HEIGHT, H, EGL_LINUX_DRM_FOURCC_EXT, DRM_FORMAT_NV12,
      EGL_DMA_BUF_PLANE0_FD_EXT, n.fd, EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0, EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)n.stride,
      EGL_DMA_BUF_PLANE1_FD_EXT, n.fd, EGL_DMA_BUF_PLANE1_OFFSET_EXT, (EGLint)(n.stride * H), EGL_DMA_BUF_PLANE1_PITCH_EXT, (EGLint)n.stride, EGL_NONE};
    EGLImageKHR img2 = createImage(dpy, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, at); CHECK(img2);
    GLuint t2, out2, fb2; glGenTextures(1, &t2); glBindTexture(GL_TEXTURE_EXTERNAL_OES, t2); imageTarget(GL_TEXTURE_EXTERNAL_OES, img2);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGenTextures(1, &out2); glBindTexture(GL_TEXTURE_2D, out2); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
    glGenFramebuffers(1, &fb2); glBindFramebuffer(GL_FRAMEBUFFER, fb2); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out2, 0);
    GLuint ps2 = prog("#version 300 es\n#extension GL_EXT_YUV_target : require\nprecision highp float;\n"
                      "uniform __samplerExternal2DY2YEXT s; out vec4 c;\n"
                      "void main(){ c=texture(s, gl_FragCoord.xy/vec2(textureSize(s,0))); }\n");
    auto other_check = [&](const char *name) {
      glBindFramebuffer(GL_FRAMEBUFFER, fb2); glViewport(0, 0, W, H); glUseProgram(ps2);
      glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_EXTERNAL_OES, t2); glDrawArrays(GL_TRIANGLES, 0, 3);
      std::vector<uint8_t> px(W * H * 4); glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
      int bad = 0, shown = 0;
      for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        const uint8_t *p = &px[(y * W + x) * 4];
        int wy = m.y[y * W + x], wu = m.u[(y / 2) * W / 2 + x / 2], wv = m.v[(y / 2) * W / 2 + x / 2];
        if (std::abs(p[0] - wy) > 1 || std::abs(p[1] - wu) > 1 || std::abs(p[2] - wv) > 1) {
          bad++; if (shown++ < 4) printf("  %s (%d,%d)=%d,%d,%d want %d,%d,%d\n", name, x, y, p[0], p[1], p[2], wy, wu, wv); }
      }
      printf("%s mismatches=%d %s\n", name, bad, bad ? "FAIL" : "PASS"); if (bad) fails++;
    };
    GLuint py = prog(yuv_fs); GLint uk = glGetUniformLocation(py, "k");
    auto draw_in_first = [&](int k) {
      CHECK(eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx));
      static GLuint p1 = 0; static GLint u1 = -1; if (!p1) { p1 = prog(yuv_fs); u1 = glGetUniformLocation(p1, "k"); }
      glBindFramebuffer(GL_FRAMEBUFFER, n.fbo); glViewport(0, 0, W, H); glUseProgram(p1); glUniform1i(u1, k);
      glDrawArrays(GL_TRIANGLES, 0, 3); draw_model(m, k, 0, W);
    };
    (void)py; (void)uk;
    // Render in the first context, flush only, sample in the second (implicit sync on the buffer).
    draw_in_first(7); glFlush();
    CHECK(eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx2)); other_check("other-flush");
    // Render, create a fence (which flushes), make the second context's GPU wait on it, sample.
    draw_in_first(8); EGLSyncKHR f = fenceCreate(dpy, EGL_SYNC_FENCE_KHR, nullptr); CHECK(f);
    CHECK(eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx2)); CHECK(fenceWait(dpy, f, 0)); other_check("other-fence");
    fenceDestroy(dpy, f);
    // Render twice with partial draws around a flush, then sample in the second context after a fence.
    CHECK(eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx));
    draw_in_first(9); glFlush(); draw_in_first(10); f = fenceCreate(dpy, EGL_SYNC_FENCE_KHR, nullptr); CHECK(f);
    CHECK(eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx2)); CHECK(fenceWait(dpy, f, 0)); other_check("other-fence2");
    fenceDestroy(dpy, f);
    glFinish();
    CHECK(eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx));
    glFinish(); compare("other-image", n, m);
  }

  // Timings: N full-screen draws, each in its own bind, glFinish around the loop.
  const int sizes[2][2] = {{1920, 1080}, {3840, 2160}};
  for (int si = 0; have && si < 2; si++) {
    const int TW = sizes[si][0], TH = sizes[si][1], N = si ? 60 : 200;
    Nv12 t = make(g, TW, TH);
    printf("SIZE %dx%d chroma shadow %.1f MB (RG8 at luma size)\n", TW, TH, TW * TH * 2 / 1e6);
    GLuint py = prog(yuv_fs); GLint uk = glGetUniformLocation(py, "k");
    GLuint pr = prog("#version 300 es\nprecision highp float; uniform int k; out vec4 c;\n"
                     "void main(){ ivec2 p=ivec2(gl_FragCoord.xy); c=vec4(float((p.x*3+p.y*5+k)&255),float((p.x*7+k)&255),float((p.y*9+k)&255),255.0)/255.0; }\n");
    GLint uk2 = glGetUniformLocation(pr, "k");
    // fb[0] RGBA8, fb[1] R8 full size, fb[2] RG8 half size (the two-pass NV12 way), fb[3] a 1x1 parking target.
    GLuint tex[4], fb[4]; glGenTextures(4, tex); glGenFramebuffers(4, fb);
    const GLenum fmts[4] = {GL_RGBA8, GL_R8, GL_RG8, GL_RGBA8};
    const int dims[4][2] = {{TW, TH}, {TW, TH}, {TW / 2, TH / 2}, {1, 1}};
    for (int i = 0; i < 4; i++) {
      glBindTexture(GL_TEXTURE_2D, tex[i]); glTexStorage2D(GL_TEXTURE_2D, 1, fmts[i], dims[i][0], dims[i][1]);
      glBindFramebuffer(GL_FRAMEBUFFER, fb[i]); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[i], 0);
    }
    GLuint other = fb[3];
    // One frame = the listed (target, w, h) passes.
    struct Pass { GLuint fb; int w, h; GLuint p; GLint u; };
    auto run = [&](const char *name, std::vector<Pass> passes, bool flush_each, bool invalidate = false) {
      glFinish(); auto t0 = std::chrono::steady_clock::now();
      for (int i = 0; i < N; i++) {
        for (auto &ps : passes) {
          glBindFramebuffer(GL_FRAMEBUFFER, ps.fb); glViewport(0, 0, ps.w, ps.h); glUseProgram(ps.p); glUniform1i(ps.u, i);
          if (invalidate) { const GLenum a = GL_COLOR_ATTACHMENT0; glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &a); }
          glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, other);   // leave the target, as a compositor would
        if (flush_each) glFlush();
      }
      glFinish();
      double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / N;
      printf("TIME %s %dx%d %.3f ms/frame\n", name, TW, TH, ms);
    };
    run("yuv-target", {{t.fbo, TW, TH, py, uk}}, false);
    run("yuv-target+flush", {{t.fbo, TW, TH, py, uk}}, true);
    run("yuv-target+invalidate+flush", {{t.fbo, TW, TH, py, uk}}, true, true);
    run("two-pass-r8+rg8half", {{fb[1], TW, TH, pr, uk2}, {fb[2], TW / 2, TH / 2, pr, uk2}}, false);
    run("two-pass-r8+rg8half+flush", {{fb[1], TW, TH, pr, uk2}, {fb[2], TW / 2, TH / 2, pr, uk2}}, true);
    run("two-pass-r8+rg8half+invalidate+flush", {{fb[1], TW, TH, pr, uk2}, {fb[2], TW / 2, TH / 2, pr, uk2}}, true, true);
    run("rgba8", {{fb[0], TW, TH, pr, uk2}}, false);
    run("rgba8+flush", {{fb[0], TW, TH, pr, uk2}}, true);
  }
  printf("RESULT yuvt fail=%d\n", fails);
  return fails ? 1 : 0;
}

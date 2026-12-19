// SPDX-License-Identifier: MIT
// Pi 5 hw lane: what a frame's tile store costs in each layout the display could take
// (hw-caps.json "store" costs for the adaptive graph; audit row 51).
// Renders N frames of a full-screen textured, blended quad into a GBM buffer with the LINEAR or
// BROADCOM_UIF modifier (imported as an EGLImage render target), glFinish per frame, and prints the
// mean ms per frame. A plain driver renderbuffer (UIF, never shared) is the baseline.
// Usage: storeprobe W H [frames=60]
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <gbm.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <unistd.h>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x egl=%x\n",__LINE__,#x,glGetError(),eglGetError());exit(2);}}while(0)
static GLuint sh(GLenum t, const char *src) {
  GLuint s = glCreateShader(t); glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); CHECK(ok); return s;
}
int main(int argc, char **argv) {
  CHECK(argc >= 3);
  const int W = atoi(argv[1]), H = atoi(argv[2]), N = argc > 3 ? atoi(argv[3]) : 60;
  int rfd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC); CHECK(rfd >= 0);
  gbm_device *gd = gbm_create_device(rfd); CHECK(gd);
  auto d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  CHECK(d && eglInitialize(d, nullptr, nullptr)); CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE};
  auto c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  CHECK(c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c));
  auto createImage = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
  auto rbStorage = (PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC)eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
  // Source texture: 1024x1024 RGBA8 noise, sampled with LINEAR so the frame is not trivially compressible.
  GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex);
  {static uint32_t buf[1024 * 1024]; uint32_t s = 1; for (auto &v : buf) { s = s * 1664525u + 1013904223u; v = s; }
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1024, 1024, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf);}
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  const char *vs = "#version 310 es\nout vec2 uv;void main(){vec2 p=vec2(float(gl_VertexID&1),float(gl_VertexID>>1))*4.0-1.0;uv=p*0.5+0.5;gl_Position=vec4(p,0,1);}\n";
  const char *fs = "#version 310 es\nprecision mediump float;uniform sampler2D s;in vec2 uv;out vec4 o;void main(){o=texture(s,uv*1.7);}\n";
  GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, vs)); glAttachShader(p, sh(GL_FRAGMENT_SHADER, fs)); glLinkProgram(p); glUseProgram(p);
  GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
  struct Case { const char *name; uint64_t mod; bool gbm; } cases[] = {
    {"renderbuffer", 0, false}, {"linear", DRM_FORMAT_MOD_LINEAR, true}, {"uif", DRM_FORMAT_MOD_BROADCOM_UIF, true}};
  for (auto &k : cases) {
    GLuint rb, fb; glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb);
    gbm_bo *bo = nullptr;
    if (k.gbm) {
      bo = gbm_bo_create_with_modifiers(gd, W, H, GBM_FORMAT_ABGR8888, &k.mod, 1);
      if (!bo) { printf("STOREPROBE %s %dx%d no-bo\n", k.name, W, H); continue; }
      int fd = gbm_bo_get_fd(bo);
      const EGLint ia[] = {EGL_WIDTH, W, EGL_HEIGHT, H, EGL_LINUX_DRM_FOURCC_EXT, DRM_FORMAT_ABGR8888,
                           EGL_DMA_BUF_PLANE0_FD_EXT, fd, EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
                           EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)gbm_bo_get_stride(bo),
                           EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, (EGLint)(k.mod & 0xffffffff),
                           EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, (EGLint)(k.mod >> 32), EGL_NONE};
      EGLImageKHR img = createImage(d, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, ia); CHECK(img != EGL_NO_IMAGE_KHR);
      rbStorage(GL_RENDERBUFFER, img);
    } else glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, W, H);
    glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glViewport(0, 0, W, H); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int i = 0; i < 5; i++) { glClear(GL_COLOR_BUFFER_BIT); glDrawArrays(GL_TRIANGLES, 0, 3); glFinish(); }
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < N; i++) { glClearColor(i * 0.01f, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); glDrawArrays(GL_TRIANGLES, 0, 3); glFinish(); }
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / N;
    printf("STOREPROBE %s %dx%d modifier=0x%llx frames=%d ms=%.3f gl=%x\n", k.name, W, H,
           bo ? (unsigned long long)gbm_bo_get_modifier(bo) : 0ull, N, ms, glGetError());
    glDeleteFramebuffers(1, &fb); glDeleteRenderbuffers(1, &rb); if (bo) gbm_bo_destroy(bo);
  }
  return 0;
}

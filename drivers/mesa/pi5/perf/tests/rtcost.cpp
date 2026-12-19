// rtcost: V3D time of a compositor-like full-screen pass (one textured quad from a 1920x1080 RGBA8 window texture)
// into scanout-style render targets: gbm BO of FORMAT/MODIFIER imported as an EGLImage renderbuffer.
//   rtcost [FRAMES]   prints one line per target: V3D ms per frame (bin/render), and a pixel CRC of the result.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <gbm.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <vector>
#include <zlib.h>

struct Q { double bin = 0, render = 0; };
static Q v3d() { Q r; FILE *f = fopen("/sys/devices/platform/axi/1002000000.gpu/gpu_stats", "r"); if (!f) return r; char l[256];
  while (fgets(l, sizeof l, f)) { char q[32]; unsigned long long ts, j, rt; if (sscanf(l, "%31s %llu %llu %llu", q, &ts, &j, &rt) == 4) {
    if (!strcmp(q, "bin")) r.bin += rt / 1e6; if (!strcmp(q, "render")) r.render += rt / 1e6; } } fclose(f); return r; }
#define DIE(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); exit(1); } while (0)

static GLuint prog(const char *vs, const char *fs) { auto sh = [](GLenum t, const char *s) { GLuint h = glCreateShader(t); glShaderSource(h, 1, &s, nullptr); glCompileShader(h);
  GLint ok; glGetShaderiv(h, GL_COMPILE_STATUS, &ok); if (!ok) { char b[1024]; glGetShaderInfoLog(h, 1024, nullptr, b); DIE("shader: %s", b); } return h; };
  GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, vs)); glAttachShader(p, sh(GL_FRAGMENT_SHADER, fs)); glLinkProgram(p); return p; }

int main(int argc, char **argv) {
  const int FR = argc > 1 ? atoi(argv[1]) : 120, W = getenv("RT_W") ? atoi(getenv("RT_W")) : 1920, H = getenv("RT_H") ? atoi(getenv("RT_H")) : 1080;
  int fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC); gbm_device *g = gbm_create_device(fd);
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_GBM_KHR, g, nullptr); if (!eglInitialize(d, nullptr, nullptr)) DIE("egl init");
  eglBindAPI(EGL_OPENGL_ES_API); EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) DIE("make current");
  printf("GL %s | %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
  auto img_rb = (PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC)eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
  // The "window": a 1920x1080 RGBA8 texture with a fixed pattern.
  std::vector<uint32_t> px(W * H); for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) px[y * W + x] = (x * 7 + y * 13) ^ (x << 8) ^ (y << 16) ^ 0xff000000u;
  GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  GLuint p = prog("#version 300 es\nout vec2 uv; void main(){ vec2 v = vec2(gl_VertexID & 1, gl_VertexID >> 1); uv = vec2(v.x, 1.0 - v.y); gl_Position = vec4(v * 2.0 - 1.0, 0, 1); }",
                  "#version 300 es\nprecision mediump float; in vec2 uv; uniform sampler2D t; out vec4 o; void main(){ o = texture(t, uv); }");
  glUseProgram(p);
  struct T { const char *name; uint32_t fourcc; uint64_t mod; } ts[] = {
    {"XR24-linear", DRM_FORMAT_XRGB8888, DRM_FORMAT_MOD_LINEAR}, {"XR24-uif", DRM_FORMAT_XRGB8888, DRM_FORMAT_MOD_BROADCOM_UIF},
    {"AR30-linear", DRM_FORMAT_ARGB2101010, DRM_FORMAT_MOD_LINEAR}, {"AR30-uif", DRM_FORMAT_ARGB2101010, DRM_FORMAT_MOD_BROADCOM_UIF},
    {"XR30-linear", DRM_FORMAT_XRGB2101010, DRM_FORMAT_MOD_LINEAR},
    {"AB4H-linear", DRM_FORMAT_ABGR16161616F, DRM_FORMAT_MOD_LINEAR}, {"AB4H-uif", DRM_FORMAT_ABGR16161616F, DRM_FORMAT_MOD_BROADCOM_UIF}};
  const char *only = getenv("RT_ONLY");
  for (int rep = 0; rep < (getenv("RT_REPS") ? atoi(getenv("RT_REPS")) : 3); rep++)
  for (auto &t : ts) { if (only && !strstr(only, t.name)) continue;
    gbm_bo *bo = gbm_bo_create_with_modifiers2(g, W, H, t.fourcc, &t.mod, 1, GBM_BO_USE_RENDERING);
    if (!bo) { printf("RT %s unavailable (gbm)\n", t.name); continue; }
    int bfd = gbm_bo_get_fd(bo); uint64_t m = gbm_bo_get_modifier(bo);
    EGLAttrib a[] = {EGL_WIDTH, W, EGL_HEIGHT, H, EGL_LINUX_DRM_FOURCC_EXT, (EGLAttrib)t.fourcc, EGL_DMA_BUF_PLANE0_FD_EXT, bfd,
      EGL_DMA_BUF_PLANE0_OFFSET_EXT, (EGLAttrib)gbm_bo_get_offset(bo, 0), EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLAttrib)gbm_bo_get_stride(bo),
      EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, (EGLAttrib)(m & 0xffffffff), EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, (EGLAttrib)(m >> 32), EGL_NONE};
    EGLImage img = eglCreateImage(d, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, a);
    if (img == EGL_NO_IMAGE) { printf("RT %s unavailable (import 0x%x)\n", t.name, eglGetError()); close(bfd); gbm_bo_destroy(bo); continue; }
    GLuint rb, fb; glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb); img_rb(GL_RENDERBUFFER, img);
    glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { printf("RT %s incomplete\n", t.name); continue; }
    glViewport(0, 0, W, H); for (int i = 0; i < 5; i++) { glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); glFinish(); }
    Q a0 = v3d();
    for (int i = 0; i < FR; i++) { glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); glFinish(); }
    Q a1 = v3d();
    std::vector<uint8_t> rd(W * H * 4); glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, rd.data());
    printf("RT %-12s mod=0x%016llx stride=%u V3D %.3f ms per frame (bin %.3f render %.3f) crc=%08lx\n", t.name, (unsigned long long)m, gbm_bo_get_stride(bo),
           (a1.bin - a0.bin + a1.render - a0.render) / FR, (a1.bin - a0.bin) / FR, (a1.render - a0.render) / FR, crc32(0, rd.data(), rd.size()));
    glDeleteFramebuffers(1, &fb); glDeleteRenderbuffers(1, &rb); eglDestroyImage(d, img); close(bfd); gbm_bo_destroy(bo);
  }
  return 0;
}

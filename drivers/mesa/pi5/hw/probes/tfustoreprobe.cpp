// SPDX-License-Identifier: MIT
// Pi 5 hw lane: where should a compute decoder (COMMAND_ASTC_FAST) put its texels?
//   uif       imageStore straight into a driver texture (UIF tiled; the current decoder path)
//   linear    imageStore into a LINEAR dma-buf texture (GBM, EGL_EXT_image_dma_buf_import +
//             GL_EXT_EGL_image_storage), as a "write raster, convert later" stage
//   linear+tfu the same, then glBlitFramebuffer into a UIF texture of the same format and size:
//             the v3d driver tries its TFU path first for such a full-size, same-format blit
// The kernel writes block-shaped like the decoder: 64 lanes, four 4x4 blocks per workgroup.
// Every mode reads back its final UIF/linear texture and checks every texel against the pattern.
// Usage: tfustoreprobe W H [reps=5] [mode=all|uif|linear|tfu] [fmt=all|rgba8|rgba16f]
// Device notes: needs /dev/dri/renderD128 for GBM; under softpipe only the uif mode runs.
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <gbm.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x egl=%x\n",__LINE__,#x,glGetError(),eglGetError());exit(2);}}while(0)
using clk = std::chrono::steady_clock;
static double ms(clk::time_point a, clk::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }

typedef void (*PFN_TexStorageEXT)(GLenum target, GLeglImageOES image, const GLint *attrib_list);

struct Fmt { const char *name; GLenum ifmt; const char *qual; uint32_t fourcc; int bpp; };
static const Fmt kFmts[] = {
  {"rgba8", GL_RGBA8, "rgba8", DRM_FORMAT_ABGR8888, 4},
  {"rgba16f", GL_RGBA16F, "rgba16f", DRM_FORMAT_ABGR16161616F, 8},
};

static uint32_t hash2(uint32_t x, uint32_t y) {
  uint32_t h = x * 0x9E3779B1u ^ (y + 0x7F4A7C15u) * 0x85EBCA77u;
  h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12;
  return h;
}

static GLuint program(const Fmt &f) {
  std::string src = std::string("#version 310 es\nprecision highp float;\nprecision highp image2D;\n") +
    "layout(local_size_x = 64) in;\n"
    "layout(" + f.qual + ", binding = 0) writeonly uniform image2D Out;\n"
    "uint hash2(uint x, uint y) { uint h = x * 0x9E3779B1u ^ (y + 0x7F4A7C15u) * 0x85EBCA77u;\n"
    "  h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; return h; }\n"
    "void main() {\n"
    "  int lane = int(gl_LocalInvocationIndex), b = lane >> 4, t = lane & 15;\n"
    "  ivec2 p = ivec2((int(gl_WorkGroupID.x) * 4 + b) * 4 + (t & 3), int(gl_WorkGroupID.y) * 4 + (t >> 2));\n"
    "  if (any(greaterThanEqual(p, imageSize(Out)))) return;\n"
    "  uint h = hash2(uint(p.x), uint(p.y));\n"
    // rgba8: the four bytes of h; rgba16f: small exact halves (multiples of 1/256 below 1)
    "  vec4 v = vec4(float(h & 255u), float((h >> 8) & 255u), float((h >> 16) & 255u), float(h >> 24)) / 255.0;\n"
    "  imageStore(Out, p, v);\n"
    "}\n";
  const char *s = src.c_str();
  GLuint sh = glCreateShader(GL_COMPUTE_SHADER); glShaderSource(sh, 1, &s, nullptr); glCompileShader(sh);
  GLint ok = 0; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
  if (!ok) { char m[2048]{}; glGetShaderInfoLog(sh, sizeof m, nullptr, m); fprintf(stderr, "COMPILE %s\n", m); exit(3); }
  GLuint pr = glCreateProgram(); glAttachShader(pr, sh); glLinkProgram(pr);
  glGetProgramiv(pr, GL_LINK_STATUS, &ok); CHECK(ok); return pr;
}

// Reads tex back (as RGBA8 or RGBA16F via a framebuffer) and counts texels off the pattern.
static long verify(GLuint tex, const Fmt &f, int W, int H) {
  GLuint fb; glGenFramebuffers(1, &fb); glBindFramebuffer(GL_READ_FRAMEBUFFER, fb);
  glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
  CHECK(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
  long bad = 0;
  if (f.bpp == 4) {
    std::vector<uint8_t> px((size_t)W * H * 4);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++) {
        uint32_t h = hash2(x, y), got; memcpy(&got, &px[((size_t)y * W + x) * 4], 4);
        bad += got != h;
      }
  } else {
    std::vector<float> px((size_t)W * H * 4);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_FLOAT, px.data());
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++) {
        uint32_t h = hash2(x, y);
        for (int c = 0; c < 4; c++) {
          // the half nearest to b/255, as the GPU's float->half store rounds it
          float want = float((h >> (8 * c)) & 255u) / 255.0f;
          bad += std::abs(px[((size_t)y * W + x) * 4 + c] - want) > 1.0f / 1024.0f;
        }
      }
  }
  glBindFramebuffer(GL_READ_FRAMEBUFFER, 0); glDeleteFramebuffers(1, &fb);
  return bad;
}

int main(int argc, char **argv) {
  setvbuf(stdout, nullptr, _IOLBF, 0);
  CHECK(argc >= 3);
  const int W = atoi(argv[1]), H = atoi(argv[2]), R = argc > 3 ? atoi(argv[3]) : 5;
  const std::string mode = argc > 4 ? argv[4] : "all", fsel = argc > 5 ? argv[5] : "all";
  int rfd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
  gbm_device *gd = rfd >= 0 ? gbm_create_device(rfd) : nullptr;
  auto d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  CHECK(d && eglInitialize(d, nullptr, nullptr)); CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE};
  auto c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  CHECK(c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c));
  const char *renderer = (const char *)glGetString(GL_RENDERER);
  printf("TFUSTORE renderer=%s %dx%d reps=%d gbm=%d\n", renderer, W, H, R, gd != nullptr);
  auto createImage = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
  auto destroyImage = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
  auto texStorageEXT = (PFN_TexStorageEXT)eglGetProcAddress("glEGLImageTargetTexStorageEXT");
  const bool can_linear = gd && createImage && texStorageEXT && strstr((const char *)glGetString(GL_EXTENSIONS), "GL_EXT_EGL_image_storage");

  for (const Fmt &f : kFmts) {
    if (fsel != "all" && fsel != f.name) continue;
    GLuint prog = program(f);
    auto dispatch = [&](GLuint tex) {
      glUseProgram(prog);
      glBindImageTexture(0, tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, f.ifmt);
      glDispatchCompute((W + 15) / 16, (H + 3) / 4, 1);
      glMemoryBarrier(GL_ALL_BARRIER_BITS);
    };
    // uif: a driver texture.
    GLuint uif; glGenTextures(1, &uif); glBindTexture(GL_TEXTURE_2D, uif); glTexStorage2D(GL_TEXTURE_2D, 1, f.ifmt, W, H);
    if (mode == "all" || mode == "uif") {
      dispatch(uif); glFinish();
      double best = 1e9;
      for (int r = 0; r < R; r++) { auto t0 = clk::now(); dispatch(uif); glFinish(); best = std::min(best, ms(t0, clk::now())); }
      long bad = verify(uif, f, W, H);
      printf("TFUSTORE %s uif store %.3f ms bad=%ld gl=%x\n", f.name, best, bad, glGetError());
    }
    if ((mode == "all" || mode == "linear" || mode == "tfu") && !can_linear) {
      printf("TFUSTORE %s linear skipped: no GBM device or GL_EXT_EGL_image_storage\n", f.name);
    } else if (mode == "all" || mode == "linear" || mode == "tfu") {
      uint64_t mod = DRM_FORMAT_MOD_LINEAR;
      gbm_bo *bo = gbm_bo_create_with_modifiers(gd, W, H, f.fourcc, &mod, 1);
      if (!bo) {
        printf("TFUSTORE %s linear skipped: GBM refused the linear %s buffer\n", f.name, f.name);
      } else {
        int fd = gbm_bo_get_fd(bo);
        EGLint ia[] = {EGL_WIDTH, W, EGL_HEIGHT, H, EGL_LINUX_DRM_FOURCC_EXT, (EGLint)f.fourcc,
                       EGL_DMA_BUF_PLANE0_FD_EXT, fd, EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
                       EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)gbm_bo_get_stride(bo),
                       EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, (EGLint)(mod & 0xffffffff),
                       EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, (EGLint)(mod >> 32), EGL_NONE};
        EGLImageKHR img = createImage(d, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, ia);
        CHECK(img != EGL_NO_IMAGE_KHR);
        GLuint lin; glGenTextures(1, &lin); glBindTexture(GL_TEXTURE_2D, lin);
        texStorageEXT(GL_TEXTURE_2D, img, nullptr); CHECK(glGetError() == GL_NO_ERROR);
        dispatch(lin); glFinish();
        double best = 1e9;
        for (int r = 0; r < R; r++) { auto t0 = clk::now(); dispatch(lin); glFinish(); best = std::min(best, ms(t0, clk::now())); }
        long bad = verify(lin, f, W, H);
        printf("TFUSTORE %s linear store %.3f ms stride=%u bad=%ld gl=%x\n", f.name, best, gbm_bo_get_stride(bo), bad, glGetError());
        if (mode == "all" || mode == "tfu") {
          // Full-size, same-format blit linear -> UIF: v3d_blit() tries v3d_tfu_blit() first.
          GLuint rf, df; glGenFramebuffers(1, &rf); glGenFramebuffers(1, &df);
          glBindFramebuffer(GL_READ_FRAMEBUFFER, rf); glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, lin, 0);
          glBindFramebuffer(GL_DRAW_FRAMEBUFFER, df); glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, uif, 0);
          auto blit = [&] { glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST); };
          blit(); glFinish();
          double bbest = 1e9, tbest = 1e9;
          for (int r = 0; r < R; r++) { auto t0 = clk::now(); blit(); glFinish(); bbest = std::min(bbest, ms(t0, clk::now())); }
          for (int r = 0; r < R; r++) { auto t0 = clk::now(); dispatch(lin); blit(); glFinish(); tbest = std::min(tbest, ms(t0, clk::now())); }
          // Clear the UIF target, blit once more and compare, so a blit that did nothing fails.
          const GLfloat zero[4] = {0, 0, 0, 0};
          glClearBufferfv(GL_COLOR, 0, zero); blit(); glFinish();
          glBindFramebuffer(GL_READ_FRAMEBUFFER, 0); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
          glDeleteFramebuffers(1, &rf); glDeleteFramebuffers(1, &df);
          long bad2 = verify(uif, f, W, H);
          printf("TFUSTORE %s linear+tfu blit %.3f ms store+blit %.3f ms bad=%ld gl=%x\n", f.name, bbest, tbest, bad2, glGetError());
        }
        glDeleteTextures(1, &lin); destroyImage(d, img); close(fd); gbm_bo_destroy(bo);
      }
    }
    glDeleteTextures(1, &uif); glDeleteProgram(prog);
  }
  printf("TFUSTORE done gl=%x\n", glGetError());
  return 0;
}

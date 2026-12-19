// SPDX-License-Identifier: MIT
// Pi 5 hw lane: audit row 40, can the TMU sample a raster (linear) 2D image?
// Allocates a LINEAR 64x64 ARGB8888 buffer with GBM on the V3D render node, fills it from the CPU
// with texel (x, y) = R x*4, G y*4, B 0x55, A 0xff, imports it with EGL_EXT_image_dma_buf_import
// and draws texelFetch of every texel into a 64x64 RGBA8 target.
// Stock Mesa samples a tiled shadow copy (the reference). Kit h23p: V3D_HW_PROBE=1
// V3D_PROBE_NO_SHADOW=1 points the TMU at the raster buffer itself, and V3D_PROBE_TBIT=n[,n]
// sets undocumented texture-state bits (133, 190, 191) to look for a raster mode.
// Prints how many texels match and the first mismatches. 64x64x4 = 16 KiB, which is also the
// size of the same image in UIF, so a misread stays inside the buffer.
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <gbm.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <cstdint>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x egl=%x\n",__LINE__,#x,glGetError(),eglGetError());exit(2);}}while(0)
static GLuint sh(GLenum t, const char *src) {
  GLuint s = glCreateShader(t); glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); CHECK(ok); return s;
}
int main() {
  const uint32_t W = 64, H = 64;
  int rfd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC); CHECK(rfd >= 0);
  gbm_device *gd = gbm_create_device(rfd); CHECK(gd);
  uint64_t lin = DRM_FORMAT_MOD_LINEAR;
  gbm_bo *bo = gbm_bo_create_with_modifiers(gd, W, H, GBM_FORMAT_ABGR8888, &lin, 1); CHECK(bo);
  int fd = gbm_bo_get_fd(bo); uint32_t stride = gbm_bo_get_stride(bo);
  CHECK(fd >= 0);
  size_t sz = (size_t)lseek(fd, 0, SEEK_END);
  uint8_t *m = (uint8_t *)mmap(nullptr, sz, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); CHECK(m != MAP_FAILED);
  dma_buf_sync sy{DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE}; ioctl(fd, DMA_BUF_IOCTL_SYNC, &sy);
  for (uint32_t y = 0; y < H; y++) for (uint32_t x = 0; x < W; x++) {
    uint8_t *q = m + y * stride + x * 4; q[0] = x * 4; q[1] = y * 4; q[2] = 0x55; q[3] = 0xff;
  }
  sy.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE; ioctl(fd, DMA_BUF_IOCTL_SYNC, &sy);
  munmap(m, sz);
  printf("RASTPROBE bo stride=%u size=%zu modifier=0x%llx\n", stride, sz, (unsigned long long)gbm_bo_get_modifier(bo));
  auto d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  CHECK(d && eglInitialize(d, nullptr, nullptr)); CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE};
  auto c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  CHECK(c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c));
  auto createImage = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
  auto target = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
  const EGLint ia[] = {EGL_WIDTH, (EGLint)W, EGL_HEIGHT, (EGLint)H, EGL_LINUX_DRM_FOURCC_EXT, DRM_FORMAT_ABGR8888,
                       EGL_DMA_BUF_PLANE0_FD_EXT, fd, EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0, EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)stride,
                       EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, 0, EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, 0, EGL_NONE};
  EGLImageKHR img = createImage(d, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, ia); CHECK(img != EGL_NO_IMAGE_KHR);
  GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); target(GL_TEXTURE_2D, img);
  // A single-level texture with the default mipmap min filter is incomplete and reads (0,0,0,1).
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  const char *vs = "#version 310 es\nvoid main(){vec2 p=vec2(float(gl_VertexID&1),float(gl_VertexID>>1))*4.0-1.0;gl_Position=vec4(p,0,1);}\n";
  const char *fs = "#version 310 es\nprecision highp float;uniform highp sampler2D s;out vec4 o;void main(){o=texelFetch(s,ivec2(gl_FragCoord.xy),0);}\n";
  GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, vs)); glAttachShader(p, sh(GL_FRAGMENT_SHADER, fs)); glLinkProgram(p); glUseProgram(p);
  GLuint vao, rb, fb; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
  glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, W, H);
  glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
  glViewport(0, 0, W, H); glDrawArrays(GL_TRIANGLES, 0, 3);
  std::vector<uint8_t> px(W * H * 4); glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
  int ok = 0, shown = 0;
  for (uint32_t y = 0; y < H; y++) for (uint32_t x = 0; x < W; x++) {
    uint8_t *q = &px[(y * W + x) * 4];
    if (q[0] == x * 4 && q[1] == y * 4 && q[2] == 0x55) ok++;
    else if (shown++ < 4) printf("  texel %u,%u got %u,%u,%u,%u (holds texel %u,%u)\n", x, y, q[0], q[1], q[2], q[3], q[0] / 4, q[1] / 4);
  }
  printf("RASTPROBE no_shadow=%s tbit=%s match=%d/%u gl=%x %s\n", getenv("V3D_PROBE_NO_SHADOW") ? getenv("V3D_PROBE_NO_SHADOW") : "-",
         getenv("V3D_PROBE_TBIT") ? getenv("V3D_PROBE_TBIT") : "-", ok, W * H, glGetError(), ok == (int)(W * H) ? "MATCH" : "");
  return 0;
}

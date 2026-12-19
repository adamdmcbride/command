// SPDX-License-Identifier: MIT
// Pi 5 hw lane: GPU copy of compressed blocks into an uncompressed texture (build hw24 level alias,
// for gl46 0065's CPU round trip). glCopyImageSubData from an ASTC 4x4 texture (16-byte blocks) into
// RGBA32UI (one texel per block) for several levels, then reads the RGBA32UI texels back through an
// FBO and compares them with the uploaded bytes. Times the copy of level 0 (glFinish around it).
// Stock v3d copies through util_resource_copy_region (CPU map of both); hw24 blits on the GPU.
// Usage: astccopyprobe [side=2048] [reps=10]
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x egl=%x\n",__LINE__,#x,glGetError(),eglGetError());exit(2);}}while(0)
int main(int argc, char **argv) {
  const int S = argc > 1 ? atoi(argv[1]) : 2048, R = argc > 2 ? atoi(argv[2]) : 10;
  auto d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  CHECK(d && eglInitialize(d, nullptr, nullptr)); CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  auto c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  CHECK(c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c));
  int levels = 0; for (int s = S; s >= 4; s >>= 1) levels++;
  GLuint src; glGenTextures(1, &src); glBindTexture(GL_TEXTURE_2D, src);
  glTexStorage2D(GL_TEXTURE_2D, levels, GL_COMPRESSED_RGBA_ASTC_4x4, S, S);
  std::vector<std::vector<uint32_t>> data(levels);
  uint32_t seed = 12345;
  for (int l = 0; l < levels; l++) {
    int s = S >> l, b = (s + 3) / 4; data[l].resize((size_t)b * b * 4);
    for (auto &v : data[l]) { seed = seed * 1664525u + 1013904223u; v = seed; }
    glCompressedTexSubImage2D(GL_TEXTURE_2D, l, 0, 0, s, s, GL_COMPRESSED_RGBA_ASTC_4x4, (GLsizei)(data[l].size() * 4), data[l].data());
  }
  CHECK(glGetError() == 0);
  int bad_levels = 0;
  for (int l = 0; l < levels; l++) {
    int s = S >> l, b = (s + 3) / 4;
    GLuint dst; glGenTextures(1, &dst); glBindTexture(GL_TEXTURE_2D, dst); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA32UI, b, b);
    double ms = 0;
    for (int r = 0; r < (l == 0 ? R : 1); r++) {
      glFinish(); auto t0 = std::chrono::steady_clock::now();
      glCopyImageSubData(src, GL_TEXTURE_2D, l, 0, 0, 0, dst, GL_TEXTURE_2D, 0, 0, 0, 0, s, s, 1);
      glFinish(); ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    if (l == 0) ms /= R;
    GLuint fb; glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst, 0);
    CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    std::vector<uint32_t> got((size_t)b * b * 4); glReadPixels(0, 0, b, b, GL_RGBA_INTEGER, GL_UNSIGNED_INT, got.data());
    size_t bad = 0, first = (size_t)-1;
    for (size_t i = 0; i < got.size(); i++) if (got[i] != data[l][i]) { if (!bad) first = i; bad++; }
    if (bad) bad_levels++;
    printf("ASTCCOPY level=%d size=%d blocks=%dx%d bad_words=%zu/%zu first=%zd ms=%.3f gl=%x\n", l, s, b, b, bad, got.size(),
           (ssize_t)first, ms, glGetError());
    glDeleteFramebuffers(1, &fb); glDeleteTextures(1, &dst);
  }
  printf("ASTCCOPY side=%d levels=%d %s\n", S, levels, bad_levels ? "FAIL" : "PASS");
  return bad_levels ? 1 : 0;
}

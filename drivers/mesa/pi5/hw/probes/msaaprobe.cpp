// SPDX-License-Identifier: MIT
// Pi 5 hw lane: which samples the rasterizer generates, and where (audit row 52, MSAA 2x/8x).
// Draws, into a SAMPLES-sample framebuffer (64x2), one quad per pixel column s that covers
// [s + t, s + 1] in x (row 0) or [1 + t, 2] in y (row 1), t = (s + 0.5) / 64. The fragment shader
// ORs gl_SampleMaskIn[0] into an r32ui image at its pixel. Sample bit i is covered iff its position
// >= t, so its x (y) position is the largest t whose pixel has the bit, to 1/64 pixel.
// Kit h24p: V3D_HW_PROBE=1 V3D_PROBE_OVERSAMPLE=n forces the Cfg Bits "Rasterizer Oversample Mode".
// Usage: msaaprobe [samples=4]
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x egl=%x\n",__LINE__,#x,glGetError(),eglGetError());exit(2);}}while(0)
static GLuint sh(GLenum t, const char *src) {
  GLuint s = glCreateShader(t); glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char b[2048]; glGetShaderInfoLog(s, 2048, nullptr, b); fprintf(stderr, "%s\n", b); }
  CHECK(ok); return s;
}
int main(int argc, char **argv) {
  const int want = argc > 1 ? atoi(argv[1]) : 4, W = 64, H = 2;
  auto d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  CHECK(d && eglInitialize(d, nullptr, nullptr)); CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  auto c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  CHECK(c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c));
  GLint nsc = 0; glGetInternalformativ(GL_RENDERBUFFER, GL_RGBA8, GL_NUM_SAMPLE_COUNTS, 1, &nsc);
  std::vector<GLint> sc(nsc > 0 ? nsc : 1); glGetInternalformativ(GL_RENDERBUFFER, GL_RGBA8, GL_SAMPLES, nsc, sc.data());
  printf("MSAAPROBE os=%s supported_samples=", getenv("V3D_PROBE_OVERSAMPLE") ? getenv("V3D_PROBE_OVERSAMPLE") : "-");
  for (int i = 0; i < nsc; i++) printf("%d%s", sc[i], i + 1 < nsc ? "," : "\n");
  GLuint rb, fb; glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb);
  if (want > 1) glRenderbufferStorageMultisample(GL_RENDERBUFFER, want, GL_RGBA8, W, H);
  else glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, W, H);
  GLint got = 0; glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &got);
  glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
  GLuint img; glGenTextures(1, &img); glBindTexture(GL_TEXTURE_2D, img); glTexStorage2D(GL_TEXTURE_2D, 1, GL_R32UI, W, H);
  std::vector<uint32_t> zero(W * H, 0); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RED_INTEGER, GL_UNSIGNED_INT, zero.data());
  glBindImageTexture(0, img, 0, GL_FALSE, 0, GL_READ_WRITE, GL_R32UI);
  const char *vs = "#version 320 es\nlayout(location=0) in vec2 p;void main(){gl_Position=vec4(p/vec2(32.0,1.0)-1.0,0,1);}\n";
  const char *fs = "#version 320 es\nprecision highp float;layout(r32ui,binding=0) uniform highp coherent uimage2D m;out vec4 o;"
                   "void main(){imageAtomicOr(m,ivec2(gl_FragCoord.xy),uint(gl_SampleMaskIn[0]));o=vec4(1);}\n";
  GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, vs)); glAttachShader(p, sh(GL_FRAGMENT_SHADER, fs)); glLinkProgram(p); glUseProgram(p);
  std::vector<float> v;
  auto quad = [&](float x0, float y0, float x1, float y1) { float q[] = {x0, y0, x1, y0, x0, y1, x1, y0, x1, y1, x0, y1}; v.insert(v.end(), q, q + 12); };
  for (int s = 0; s < W; s++) { float t = (s + 0.5f) / 64.0f; quad(s + t, 0, s + 1, 1); quad(s, 1 + t, s + 1, 2); }
  GLuint vao, vb; glGenVertexArrays(1, &vao); glBindVertexArray(vao); glGenBuffers(1, &vb); glBindBuffer(GL_ARRAY_BUFFER, vb);
  glBufferData(GL_ARRAY_BUFFER, v.size() * 4, v.data(), GL_STATIC_DRAW); glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
  glViewport(0, 0, W, H); glClear(GL_COLOR_BUFFER_BIT); glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(v.size() / 2));
  glMemoryBarrier(GL_ALL_BARRIER_BITS); glFinish();
  GLuint rfb; glGenFramebuffers(1, &rfb); glBindFramebuffer(GL_FRAMEBUFFER, rfb); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, img, 0);
  std::vector<uint32_t> m(W * H * 4); glReadPixels(0, 0, W, H, GL_RGBA_INTEGER, GL_UNSIGNED_INT, m.data());
  uint32_t all = 0; for (int i = 0; i < W * H; i++) all |= m[i * 4];
  printf("MSAAPROBE os=%s samples_asked=%d got=%d mask_bits_seen=0x%x full_pixel_mask=0x%x gl=%x\n",
         getenv("V3D_PROBE_OVERSAMPLE") ? getenv("V3D_PROBE_OVERSAMPLE") : "-", want, got, all, m[0], glGetError());
  for (int b = 0; b < 32; b++) {
    if (!(all >> b & 1)) continue;
    int xs = -1, ys = -1;
    for (int s = 0; s < W; s++) { if (m[s * 4] >> b & 1) xs = s; if (m[(W + s) * 4] >> b & 1) ys = s; }
    printf("MSAAPROBE   sample bit %d at x=%.4f y=%.4f (1/64 px; -1 = never covered)\n", b, xs < 0 ? -1.0 : (xs + 0.5) / 64.0 + 1 / 128.0,
           ys < 0 ? -1.0 : (ys + 0.5) / 64.0 + 1 / 128.0);
  }
  printf("MSAAPROBE   row0 masks:"); for (int s = 0; s < W; s += 4) printf(" %x", m[s * 4]); printf("\n");
  return 0;
}

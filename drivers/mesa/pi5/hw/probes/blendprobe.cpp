// SPDX-License-Identifier: MIT
// Pi 5 hw lane: what the TLB's extra blend modes compute (audit row 53, KHR_blend_equation_advanced).
// The Blend Mode enum has ADD SUB RSUB MIN MAX and then MUL=5 SCREEN=6 DARKEN=7 LIGHTEN=8; 9-15 are
// undocumented. Mesa never uses 5-8: advanced blending runs in the shader through framebuffer fetch.
// An 8x8 RGBA8 target holds 64 destination colours; a quad draws 64 source colours over it with
// blending on, the given factors and kit h25p's V3D_PROBE_BLEND_MODE forcing the mode. Each result is
// printed with the KHR formula for the candidate mode (premultiplied: f(Cs,Cd)*As*Ad + Cs*(1-Ad) +
// Cd*(1-As)) and the plain f(Cs,Cd), so the closest one names what the hardware does.
// Usage: blendprobe [srcfactor=ONE] [dstfactor=ONE] [samples printed=8]
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x egl=%x\n",__LINE__,#x,glGetError(),eglGetError());exit(2);}}while(0)
static GLuint sh(GLenum t, const char *src) {
  GLuint s = glCreateShader(t); glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); CHECK(ok); return s;
}
static GLenum factor(const char *n) { return !strcmp(n, "ZERO") ? GL_ZERO : !strcmp(n, "SRC_ALPHA") ? GL_SRC_ALPHA : GL_ONE; }
static float f_of(int m, float s, float d) {
  switch (m) { case 5: return s * d; case 6: return s + d - s * d; case 7: return fminf(s, d); case 8: return fmaxf(s, d);
  case 3: return fminf(s, d); case 4: return fmaxf(s, d); default: return s + d; }
}
static uint8_t col(int i, int k, int salt) { return (uint8_t)((i * 37 + k * 91 + salt * 53) * 7 & 0xff); }
int main(int argc, char **argv) {
  const char *sf = argc > 1 ? argv[1] : "ONE", *df = argc > 2 ? argv[2] : "ONE"; const int show = argc > 3 ? atoi(argv[3]) : 8;
  const int mode = getenv("V3D_PROBE_BLEND_MODE") ? atoi(getenv("V3D_PROBE_BLEND_MODE")) : 0;
  auto d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  CHECK(d && eglInitialize(d, nullptr, nullptr)); CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE};
  auto c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  CHECK(c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c));
  const int W = 8, H = 8;
  std::vector<uint8_t> dst(W * H * 4), src(W * H * 4);
  for (int i = 0; i < W * H; i++) for (int k = 0; k < 4; k++) { dst[i * 4 + k] = col(i, k, 1); src[i * 4 + k] = col(i, k, 2); }
  GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, dst.data());
  GLuint s; glGenTextures(1, &s); glBindTexture(GL_TEXTURE_2D, s); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, src.data());
  GLuint fb; glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
  const char *vs = "#version 310 es\nvoid main(){vec2 p=vec2(float(gl_VertexID&1),float(gl_VertexID>>1))*4.0-1.0;gl_Position=vec4(p,0,1);}\n";
  const char *fs = "#version 310 es\nprecision highp float;uniform highp sampler2D s;out vec4 o;void main(){o=texelFetch(s,ivec2(gl_FragCoord.xy),0);}\n";
  GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, vs)); glAttachShader(p, sh(GL_FRAGMENT_SHADER, fs)); glLinkProgram(p); glUseProgram(p);
  GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
  glViewport(0, 0, W, H); glEnable(GL_BLEND); glBlendFunc(factor(sf), factor(df)); glBlendEquation(GL_FUNC_ADD);
  glDrawArrays(GL_TRIANGLES, 0, 3);
  std::vector<uint8_t> out(W * H * 4); glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
  // Scores: mean absolute error (in 1/255) of each candidate over all 64x4 channels.
  double e_plain = 0, e_khr = 0, e_src = 0, e_dst = 0;
  for (int i = 0; i < W * H; i++) {
    const float As = src[i * 4 + 3] / 255.f, Ad = dst[i * 4 + 3] / 255.f;
    for (int k = 0; k < 4; k++) {
      const float S = src[i * 4 + k] / 255.f, D = dst[i * 4 + k] / 255.f, g = out[i * 4 + k] / 255.f;
      const float plain = fminf(1, f_of(mode, S, D));
      const float khr = k == 3 ? As + Ad - As * Ad : fminf(1, f_of(mode, S, D) * As * Ad + S * (1 - Ad) + D * (1 - As));
      e_plain += fabsf(g - plain); e_khr += fabsf(g - khr); e_src += fabsf(g - S); e_dst += fabsf(g - D);
    }
  }
  const double n = W * H * 4 / 255.0;
  printf("BLENDPROBE mode=%d factors=%s,%s err(1/255): plain_f=%.2f khr=%.2f src=%.2f dst=%.2f gl=%x\n", mode, sf, df,
         e_plain / n, e_khr / n, e_src / n, e_dst / n, glGetError());
  for (int i = 0; i < show; i++)
    printf("BLENDPROBE   src %3u %3u %3u %3u dst %3u %3u %3u %3u -> %3u %3u %3u %3u\n", src[i*4], src[i*4+1], src[i*4+2], src[i*4+3],
           dst[i*4], dst[i*4+1], dst[i*4+2], dst[i*4+3], out[i*4], out[i*4+1], out[i*4+2], out[i*4+3]);
  return 0;
}

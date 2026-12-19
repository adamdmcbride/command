// SPDX-License-Identifier: MIT
// f32probe: what the V3D TMU returns for 32-bit float textures with LINEAR filters, before
// OES_texture_float_linear is emulated. A 4x1 RGBA32F texture holds 0, 1, 2, 3 in .r; samples between
// texel centres show nearest (an integer), filtered (a fraction) or anything else. A 2-level texture
// (level 0 = 10, level 1 = 20) with LINEAR_MIPMAP_LINEAR at textureLod 0.5 shows which level is used.
// The same runs with REPEAT, MIRRORED_REPEAT, CLAMP_TO_EDGE and CLAMP_TO_BORDER at u outside [0,1].
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <cstdio>
#include <cstring>

static GLuint prog(const char *fs)
{
  const char *vs = "#version 310 es\nin vec2 pos; void main(){ gl_Position = vec4(pos,0.0,1.0); }";
  GLuint p = glCreateProgram();
  for (int i = 0; i < 2; i++) {
    GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
    const char *src = i ? fs : vs;
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[512]; glGetShaderInfoLog(s, 512, nullptr, l); printf("compile: %s\n", l); }
    glAttachShader(p, s);
  }
  glBindAttribLocation(p, 0, "pos");
  glLinkProgram(p);
  return p;
}

int main()
{
  setvbuf(stdout, nullptr, _IOLBF, 0);
  EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(d, nullptr, nullptr);
  eglBindAPI(EGL_OPENGL_ES_API);
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);

  // Output: one RGBA32F pixel per sample point, 16 points in a 16x1 target.
  GLuint out, fb;
  glGenTextures(1, &out);
  glBindTexture(GL_TEXTURE_2D, out);
  glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA32F, 16, 1);
  glGenFramebuffers(1, &fb);
  glBindFramebuffer(GL_FRAMEBUFFER, fb);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out, 0);
  glViewport(0, 0, 16, 1);

  GLuint t;
  glGenTextures(1, &t);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, t);
  glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA32F, 4, 1);
  const float px[16] = {0, 0, 0, 1, 1, 0, 0, 1, 2, 0, 0, 1, 3, 0, 0, 1};
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 1, GL_RGBA, GL_FLOAT, px);
  // u for output pixel i: -0.5 .. 1.375 in steps of 0.125 (texel centres are 0.125, 0.375, 0.625, 0.875).
  GLuint p = prog("#version 310 es\nprecision highp float; uniform highp sampler2D s; out vec4 o;"
                  "void main(){ float u = -0.5 + floor(gl_FragCoord.x) * 0.125; o = textureLod(s, vec2(u, 0.5), 0.0); }");
  glUseProgram(p);
  static const float q[] = {-1, -1, 1, -1, -1, 1, 1, 1};
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, q);
  glEnableVertexAttribArray(0);
  const GLenum wraps[4] = {GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_BORDER};
  const char *wn[4] = {"repeat", "mirror", "edge", "border"};
  const float border[4] = {9, 9, 9, 9};
  glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
  for (int filt = 0; filt < 2; filt++) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt ? GL_LINEAR : GL_NEAREST);
    for (int w = 0; w < 4; w++) {
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wraps[w]);
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
      float r[64];
      glReadPixels(0, 0, 16, 1, GL_RGBA, GL_FLOAT, r);
      printf("F32 %s %-6s", filt ? "linear " : "nearest", wn[w]);
      for (int i = 0; i < 16; i++) printf(" %g", r[i * 4]);
      printf("  err=0x%x\n", glGetError());
    }
  }
  // Mip selection with LINEAR_MIPMAP_LINEAR at fractional LODs.
  GLuint m;
  glGenTextures(1, &m);
  glBindTexture(GL_TEXTURE_2D, m);
  glTexStorage2D(GL_TEXTURE_2D, 2, GL_RGBA32F, 2, 2);
  const float l0[16] = {10, 0, 0, 1, 10, 0, 0, 1, 10, 0, 0, 1, 10, 0, 0, 1}, l1[4] = {20, 0, 0, 1};
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 2, 2, GL_RGBA, GL_FLOAT, l0);
  glTexSubImage2D(GL_TEXTURE_2D, 1, 0, 0, 1, 1, GL_RGBA, GL_FLOAT, l1);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  GLuint pm = prog("#version 310 es\nprecision highp float; uniform highp sampler2D s; out vec4 o;"
                   "void main(){ float l = floor(gl_FragCoord.x) * 0.125; o = textureLod(s, vec2(0.5), l); }");
  glUseProgram(pm);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  float r[64];
  glReadPixels(0, 0, 16, 1, GL_RGBA, GL_FLOAT, r);
  printf("F32 mip lod 0..1.875 step 0.125:");
  for (int i = 0; i < 16; i++) printf(" %g", r[i * 4]);
  printf("  err=0x%x\n", glGetError());
  // The same through a 16F texture, which the TMU does filter, as the reference.
  GLuint h;
  glGenTextures(1, &h);
  glBindTexture(GL_TEXTURE_2D, h);
  glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA16F, 4, 1);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 1, GL_RGBA, GL_FLOAT, px);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glUseProgram(p);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glReadPixels(0, 0, 16, 1, GL_RGBA, GL_FLOAT, r);
  printf("F16 linear edge  ");
  for (int i = 0; i < 16; i++) printf(" %g", r[i * 4]);
  printf("  err=0x%x\n", glGetError());
  printf("F32PROBE_DONE\n");
  return 0;
}

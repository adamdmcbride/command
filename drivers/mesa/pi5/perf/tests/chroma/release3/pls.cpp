// SPDX-License-Identifier: MIT
// Recording-only adapter of standards/probes/esext13.cpp. No pixel verdict.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cerrno>
#include <unistd.h>
#define PLS_ENABLE 0x8F64
#define PLS_SIZE 0x8F63 /* MAX_..._FAST_SIZE_EXT */
// Recording-only test.
static bool has(const char *e) { const char *s = (const char *)glGetString(GL_EXTENSIONS); return s && strstr(s, e); }
static char logbuf[4096];
static GLuint prog(const char *fs) {
  static const char *vs = "#version 300 es\nin vec2 a; void main(){ gl_Position = vec4(a, 0., 1.); }";
  GLuint p = glCreateProgram();
  for (int i = 0; i < 2; i++) {
    GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); glShaderSource(s, 1, i ? &fs : &vs, nullptr); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); if (!ok) glGetShaderInfoLog(s, sizeof(logbuf)-strlen(logbuf), nullptr, logbuf + strlen(logbuf)); glAttachShader(p, s);
  }
  glBindAttribLocation(p, 0, "a"); glLinkProgram(p); GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) glGetProgramInfoLog(p, sizeof(logbuf)-strlen(logbuf), nullptr, logbuf + strlen(logbuf));
  return ok ? p : 0;
}
#define HDR "#version 300 es\n#extension GL_EXT_shader_pixel_local_storage : require\nprecision highp float;\n"
#define BLOCK "{ layout(rgba8) mediump vec4 a; layout(r32ui) highp uint n; layout(r11f_g11f_b10f) mediump vec3 f; layout(rg16f) mediump vec2 h; } pls;\n"
int main() {
  if (access("/dev/dri", F_OK) != -1 || errno != ENOENT) return 1;
  const char *shim = std::getenv("LD_PRELOAD");
  if (!shim || !strstr(shim, "libv3d_noop_drm_shim.so") ||
      std::getenv("MESA_GLES_VERSION_OVERRIDE") || std::getenv("MESA_EXTENSION_OVERRIDE"))
    return 1;
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  if (!gpd) return 1;
  EGLDisplay d = gpd(EGL_PLATFORM_SURFACELESS_MESA, (void *)EGL_DEFAULT_DISPLAY, nullptr);
  if (!eglInitialize(d, nullptr, nullptr) || !eglBindAPI(EGL_OPENGL_ES_API)) return 1;
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
  if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) return 1;
  if (!c || !glGetString(GL_RENDERER) || !strstr((const char*)glGetString(GL_RENDERER),"V3D")) return 1;
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  if (!has("GL_EXT_shader_pixel_local_storage")) return 3;
  GLint sz = 0, fsz = 0; glGetIntegerv(PLS_SIZE, &sz); glGetIntegerv(0x8F67 /* MAX_SHADER_PIXEL_LOCAL_STORAGE_SIZE_EXT */, &fsz);
  if (sz < 16 || fsz < 16 || glGetError() != GL_NO_ERROR) return 3;
  GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 32, 32);
  GLuint f; glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) return 2;
  glViewport(0, 0, 32, 32); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
  // Pass 1 values: a = (x/32, y/32, 0.5, 1), n = x*1000+y, f = (x/8, y/8, 2), h = (x, -y)
  GLuint p1 = prog(HDR "__pixel_local_outEXT P " BLOCK
    "void main(){ ivec2 q = ivec2(gl_FragCoord.xy); pls.a = vec4(vec2(q) / 32., .5, 1.); pls.n = uint(q.x * 1000 + q.y);"
    " pls.f = vec3(vec2(q) / 8., 2.); pls.h = vec2(float(q.x), -float(q.y)); }");
  GLuint p2 = prog(HDR "__pixel_localEXT P " BLOCK
    "void main(){ if (gl_FragCoord.x < 16.) { pls.n += 1u; pls.a.g += .25; } }");
  GLuint p3 = prog(HDR "__pixel_local_inEXT P " BLOCK "out vec4 o;\n"
    "void main(){ ivec2 q = ivec2(gl_FragCoord.xy); bool left = q.x < 16;"
    " uint wn = uint(q.x * 1000 + q.y) + (left ? 1u : 0u); vec4 wa = vec4(vec2(q) / 32., .5, 1.); if (left) wa.g += .25;"
    " bool ok_n = pls.n == wn; bool ok_a = all(lessThan(abs(pls.a - wa), vec4(1.5 / 255.)));"
    " bool ok_f = all(lessThan(abs(pls.f - vec3(vec2(q) / 8., 2.)), vec3(0.07)));"
    " bool ok_h = pls.h == vec2(float(q.x), -float(q.y));"
    " o = vec4(ok_n ? 0. : 1., (ok_n && ok_a && ok_f && ok_h) ? 1. : 0., ok_a ? 0. : 1., (ok_f ? .5 : 0.) + (ok_h ? .5 : 0.)); }");
  static const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad); glEnableVertexAttribArray(0);
  glColorMask(GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE);
  glEnable(PLS_ENABLE); GLenum ee = glGetError();
  if (p1) { glUseProgram(p1); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
  if (p2) { glUseProgram(p2); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
  glFlush(); // force a job split: PLS must survive the TLB store/load
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  if (p3) { glUseProgram(p3); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
  glDisable(PLS_ENABLE); GLenum de = glGetError();
  if (!p1 || !p2 || !p3 || ee || de) { fprintf(stderr,"PLS_FAIL %x %x %s\n",ee,de,logbuf);return 2; }
  printf("PLS_RECORDED programs=3 size=%d max=%d errors=0\n",sz,fsz);
  eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
  eglDestroyContext(d,c);
  eglTerminate(d);
  return 0;
}

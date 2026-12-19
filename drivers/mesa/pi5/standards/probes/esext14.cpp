// Pi 5 standards lane: GPU check for EXT_separate_depth_stencil (sds.patch).
// 32x32 RGBA8 + DEPTH_COMPONENT24 renderbuffer + STENCIL_INDEX8 renderbuffer (separate images).
//  pass 1: left half at z=0.2 writes stencil 1 (colour masked off), depth test on;
//  glFlush (job split: depth and stencil must be stored to and loaded from their own images);
//  pass 2: full quad at z=0.5, stencil EQUAL 1, depth LESS -> nothing passes on the left (depth 0.2 < 0.5 fails),
//          nothing on the right (stencil 0);
//  pass 3: full quad at z=0.1, stencil EQUAL 1, depth LESS -> left half green, right stays black.
// Also: the same stencil RB as a texture-backed packed DEPTH24_STENCIL8 depth attachment -> FRAMEBUFFER_UNSUPPORTED.
// Then a texture pair: DEPTH_COMPONENT32F texture + STENCIL_INDEX8 texture (OES_texture_stencil8 / ES 3.2), same test.
// Prints ESEXT14 pass=N fail=M skip=K.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <cstdio>
#include <cstring>
static int np, nf, ns;
static void res(const char *n, bool ok, const char *d) { printf("%s %s %s\n", ok ? "PASS" : "FAIL", n, d); ok ? np++ : nf++; }
static bool has(const char *e) { const char *s = (const char *)glGetString(GL_EXTENSIONS); return s && strstr(s, e); }
static GLuint prog;
static GLint uz;
static void quad(float x0, float x1, float z) {
  const float v[] = {x0, -1, x1, -1, x0, 1, x1, 1};
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, v); glEnableVertexAttribArray(0);
  glUniform1f(uz, z); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
static void run(const char *name, GLuint f) {
  glBindFramebuffer(GL_FRAMEBUFFER, f);
  GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
  glViewport(0, 0, 32, 32); glClearColor(0, 0, 0, 1); glClearDepthf(1); glClearStencil(0);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
  glUseProgram(prog); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS); glEnable(GL_STENCIL_TEST);
  glColorMask(0, 0, 0, 0); glStencilFunc(GL_ALWAYS, 1, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
  quad(-1, 0, 0.2f);
  glFlush();
  glColorMask(1, 1, 1, 1); glStencilFunc(GL_EQUAL, 1, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
  quad(-1, 1, 0.5f);
  glFlush();
  quad(-1, 1, 0.1f);
  glDisable(GL_DEPTH_TEST); glDisable(GL_STENCIL_TEST);
  static unsigned char px[32 * 32 * 4]; glReadPixels(0, 0, 32, 32, GL_RGBA, GL_UNSIGNED_BYTE, px);
  int left = 0, right = 0;
  for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
    const unsigned char *p = px + (y * 32 + x) * 4;
    if (x < 16 && p[1] == 255 && p[0] == 0) left++;
    if (x >= 16 && p[1] == 0) right++;
  }
  char d[256]; snprintf(d, sizeof d, "status=0x%x left_green=%d/512 right_black=%d/512 err=0x%x", st, left, right, glGetError());
  res(name, st == GL_FRAMEBUFFER_COMPLETE && left == 512 && right == 512, d);
}
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, (void *)EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(dpy, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  if (!has("GL_EXT_separate_depth_stencil")) { printf("SKIP sds\nESEXT14 pass=0 fail=0 skip=1\n"); return 0; }
  const char *vs = "#version 300 es\nin vec2 a; uniform float z; void main(){ gl_Position = vec4(a, z * 2. - 1., 1.); }";
  const char *fs = "#version 300 es\nprecision mediump float; out vec4 o; void main(){ o = vec4(0., 1., 0., 1.); }";
  prog = glCreateProgram();
  for (int i = 0; i < 2; i++) { GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); glShaderSource(s, 1, i ? &fs : &vs, nullptr); glCompileShader(s); glAttachShader(prog, s); }
  glBindAttribLocation(prog, 0, "a"); glLinkProgram(prog); uz = glGetUniformLocation(prog, "z");
  GLuint col, dep, ste; glGenRenderbuffers(1, &col); glGenRenderbuffers(1, &dep); glGenRenderbuffers(1, &ste);
  glBindRenderbuffer(GL_RENDERBUFFER, col); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 32, 32);
  glBindRenderbuffer(GL_RENDERBUFFER, dep); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, 32, 32);
  glBindRenderbuffer(GL_RENDERBUFFER, ste); glRenderbufferStorage(GL_RENDERBUFFER, GL_STENCIL_INDEX8, 32, 32);
  GLuint f; glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, col);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, dep);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, ste);
  run("sds_renderbuffers_d24_s8", f);
  // Packed depth-stencil as depth plus a separate stencil: allowed to be refused.
  GLuint ds; glGenRenderbuffers(1, &ds); glBindRenderbuffer(GL_RENDERBUFFER, ds); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, 32, 32);
  GLuint f2; glGenFramebuffers(1, &f2); glBindFramebuffer(GL_FRAMEBUFFER, f2);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, col);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, ds);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, ste);
  GLenum s2 = glCheckFramebufferStatus(GL_FRAMEBUFFER);
  char d[128]; snprintf(d, sizeof d, "status=0x%x (want 0x8cdd)", s2);
  res("sds_packed_refused", s2 == GL_FRAMEBUFFER_UNSUPPORTED, d);
  // Textures: DEPTH_COMPONENT32F + STENCIL_INDEX8.
  GLuint td, ts; glGenTextures(1, &td); glGenTextures(1, &ts);
  glBindTexture(GL_TEXTURE_2D, td); glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT32F, 32, 32);
  glBindTexture(GL_TEXTURE_2D, ts); glTexStorage2D(GL_TEXTURE_2D, 1, GL_STENCIL_INDEX8, 32, 32);
  GLuint f3; glGenFramebuffers(1, &f3); glBindFramebuffer(GL_FRAMEBUFFER, f3);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, col);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, td, 0);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_TEXTURE_2D, ts, 0);
  run("sds_textures_d32f_s8", f3);
  printf("ESEXT14 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}

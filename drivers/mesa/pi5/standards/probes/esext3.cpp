// Pi 5 standards lane: GPU checks for QCOM_alpha_test, EXT_multisampled_compatibility, EXT_debug_marker.
// Surfaceless EGL, ES 3.2 context (alpha test also on an ES 2.0 context). Prints ESEXT3 pass=N fail=M skip=K.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <vector>

static int npass, nfail, nskip;
static void res(const char *n, bool ok, const char *d = "") { printf("%s %s %s\n", ok ? "PASS" : "FAIL", n, d); ok ? npass++ : nfail++; }
static void skip(const char *n, const char *d) { printf("SKIP %s %s\n", n, d); nskip++; }
static bool has(const char *e) {
  GLint n = 0; glGetIntegerv(GL_NUM_EXTENSIONS, &n);
  for (GLint i = 0; i < n; i++) if (!strcmp((const char *)glGetStringi(GL_EXTENSIONS, i), e)) return true;
  return false;
}
static bool has2(const char *e) { const char *s = (const char *)glGetString(GL_EXTENSIONS); return s && strstr(s, e); }

static EGLDisplay dpy;
static EGLContext mk(int major) {
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, major, EGL_CONTEXT_MINOR_VERSION, major == 3 ? 2 : 0, EGL_NONE};
  EGLContext c = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
  eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  return c;
}
static GLuint prog(const char *vs, const char *fs) {
  GLuint p = glCreateProgram();
  for (int i = 0; i < 2; i++) {
    GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
    glShaderSource(s, 1, i ? &fs : &vs, nullptr); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[1024]; glGetShaderInfoLog(s, 1024, nullptr, l); printf("compile: %s\n", l); }
    glAttachShader(p, s);
  }
  glBindAttribLocation(p, 0, "p"); glLinkProgram(p); return p;
}
static void quad() {
  static const float v[] = {-1, -1, 1, -1, -1, 1, 1, 1};
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, v); glEnableVertexAttribArray(0);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void alpha_test(bool es2) {
  const char *tag = es2 ? "qcom_alpha_test.es2" : "qcom_alpha_test.es32";
  bool ok = es2 ? has2("GL_QCOM_alpha_test") : has("GL_QCOM_alpha_test");
  if (!ok) { skip(tag, "not exposed"); return; }
  auto AlphaFuncQCOM = (void (*)(GLenum, GLclampf))eglGetProcAddress("glAlphaFuncQCOM");
  if (!AlphaFuncQCOM) { res(tag, false, "no glAlphaFuncQCOM"); return; }
  GLuint t, f; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
  glViewport(0, 0, 64, 1);
  // alpha ramps 0..1 across x; colour green.
  GLuint p = prog("attribute vec2 p; varying float a; void main(){ a = p.x*0.5+0.5; gl_Position = vec4(p,0.,1.); }",
                  "precision highp float; varying float a; void main(){ gl_FragColor = vec4(0.,1.,0.,a); }");
  glUseProgram(p);
  struct C { GLenum fn; float ref; const char *n; } cs[] = {{GL_GREATER, 0.5f, "greater"}, {GL_LESS, 0.25f, "less"}, {GL_NEVER, 0, "never"}, {GL_ALWAYS, 0, "always"}};
  int bad = 0; char d[160];
  for (auto &c : cs) {
    glDisable(0x0BC0); glClearColor(1, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    glEnable(0x0BC0); AlphaFuncQCOM(c.fn, c.ref);
    GLboolean en = glIsEnabled(0x0BC0); GLint fn = 0; GLfloat ref = -1;
    glGetIntegerv(0x0BC1, &fn); glGetFloatv(0x0BC2, &ref);
    if (!en || (GLenum)fn != c.fn || fabsf(ref - c.ref) > 1e-6f) bad++;
    quad();
    unsigned char px[64 * 4]; glReadPixels(0, 0, 64, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    for (int x = 0; x < 64; x++) {
      float a = (x + 0.5f) / 64.f; bool keep;
      switch (c.fn) { case GL_GREATER: keep = a > c.ref; break; case GL_LESS: keep = a < c.ref; break; case GL_NEVER: keep = false; break; default: keep = true; }
      if (fabsf(a - c.ref) < 2.f / 64) continue;  // skip texels at the threshold
      bool green = px[x * 4 + 1] > 200 && px[x * 4] < 50;
      if (green != keep) bad++;
    }
  }
  glDisable(0x0BC0);
  GLenum e = glGetError();
  snprintf(d, sizeof d, "bad=%d err=0x%x", bad, e);
  res(tag, bad == 0 && e == 0, d);
  glDeleteProgram(p); glDeleteFramebuffers(1, &f); glDeleteTextures(1, &t); glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static void ms_compat() {
  if (!has("GL_EXT_multisampled_compatibility")) { skip("ms_compat", "not exposed"); return; }
  const GLenum MS = 0x809D, A1 = 0x809F;
  // enable state + queries
  bool st = glIsEnabled(MS) == GL_TRUE;  // default on
  glDisable(MS); st = st && !glIsEnabled(MS);
  GLboolean b = 1; glGetBooleanv(MS, &b); st = st && !b;
  glEnable(MS); glEnable(A1); glGetBooleanv(A1, &b); st = st && b && glIsEnabled(A1);
  glDisable(A1);
  GLenum e = glGetError(); char d[160];
  snprintf(d, sizeof d, "err=0x%x", e); res("ms_compat.state", st && !e, d);
  // 4x MSAA FBO: an edge-on triangle gives partial coverage with MULTISAMPLE on, binary with it off.
  GLuint rb, ms, rt, tex;
  glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb);
  glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, 32, 32);
  glGenFramebuffers(1, &ms); glBindFramebuffer(GL_FRAMEBUFFER, ms);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
  glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 32, 32);
  glGenFramebuffers(1, &rt); glBindFramebuffer(GL_FRAMEBUFFER, rt);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
  GLuint p = prog("#version 300 es\nin vec2 p; void main(){ gl_Position = vec4(p,0.,1.); }",
                  "#version 300 es\nprecision highp float; uniform float a; out vec4 o; void main(){ o = vec4(1.,1.,1.,a); }");
  glUseProgram(p);
  static const float tri[] = {-1, -1, 1, -0.9f, -1, 1};
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, tri); glEnableVertexAttribArray(0);
  auto run = [&](bool msaa, bool a2one, float a, int &partial, int &alpha255) {
    glBindFramebuffer(GL_FRAMEBUFFER, ms); glViewport(0, 0, 32, 32);
    msaa ? glEnable(MS) : glDisable(MS); a2one ? glEnable(A1) : glDisable(A1);
    glUniform1f(glGetUniformLocation(p, "a"), a);
    glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT); glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, ms); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, rt);
    glBlitFramebuffer(0, 0, 32, 32, 0, 0, 32, 32, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, rt);
    std::vector<unsigned char> px(32 * 32 * 4); glReadPixels(0, 0, 32, 32, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    partial = 0; alpha255 = 0;
    for (int i = 0; i < 32 * 32; i++) {
      int r = px[i * 4]; if (r > 10 && r < 245) partial++;
      if (px[i * 4 + 3] == 255 && r == 255) alpha255++;
    }
  };
  int pOn, aOn, pOff, aOff, pA1, aA1, pA0, aA0;
  run(true, false, 1.f, pOn, aOn); run(false, false, 1.f, pOff, aOff);
  snprintf(d, sizeof d, "partial_on=%d partial_off=%d", pOn, pOff);
  res("ms_compat.multisample_toggle", pOn > 8 && pOff == 0, d);
  run(true, true, 0.25f, pA1, aA1); run(true, false, 0.25f, pA0, aA0);
  snprintf(d, sizeof d, "full_alpha_with_a2one=%d without=%d", aA1, aA0);
  res("ms_compat.alpha_to_one", aA1 > 100 && aA0 == 0, d);
  glDisable(A1); glEnable(MS);
  e = glGetError(); snprintf(d, sizeof d, "err=0x%x", e); res("ms_compat.no_error", !e, d);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static void markers() {
  if (!has("GL_EXT_debug_marker")) { skip("debug_marker", "not exposed"); return; }
  auto ins = (void (*)(GLsizei, const GLchar *))eglGetProcAddress("glInsertEventMarkerEXT");
  auto push = (void (*)(GLsizei, const GLchar *))eglGetProcAddress("glPushGroupMarkerEXT");
  auto pop = (void (*)(void))eglGetProcAddress("glPopGroupMarkerEXT");
  if (!ins || !push || !pop) { res("debug_marker", false, "missing entry point"); return; }
  ins(0, "event"); ins(5, "eventXYZ"); push(0, "group"); push(3, "abcdef"); pop(); pop(); pop(); pop();
  GLenum e = glGetError(); char d[64]; snprintf(d, sizeof d, "err=0x%x", e);
  res("debug_marker", !e, d);
}

int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(dpy, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLContext c3 = mk(3);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  alpha_test(false); ms_compat(); markers();
  eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); eglDestroyContext(dpy, c3);
  EGLContext c2 = mk(2); alpha_test(true);
  eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); eglDestroyContext(dpy, c2);
  printf("ESEXT3 pass=%d fail=%d skip=%d\n", npass, nfail, nskip);
  return nfail ? 1 : 0;
}

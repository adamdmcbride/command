// Pi 5 standards lane: GPU check for QCOM_binning_control, QCOM_writeonly_rendering and QCOM_tiled_rendering
// (ES 2.0 context). Prints ESEXT9 pass=N fail=M skip=K.
//  binning: Hint(BINNING_CONTROL_HINT_QCOM, each mode) round-trips through GetIntegerv; a bad mode is INVALID_ENUM.
//  writeonly: depth test LESS against a cleared depth of 0 would reject everything and blending would halve the
//             colour; with WRITEONLY_RENDERING_QCOM on, the quad lands unblended, a depth Clear is ignored, and
//             Disable brings both stages back.
//  tiled: Start/End errors (nested, End without Start, Enable(WRITEONLY) inside), and rendering inside a tile
//         with preserve bit 0 set keeps the colour outside the drawn area.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstring>
#define BINNING 0x8FB0
#define WRITEONLY 0x8823
static int np, nf, ns;
static void res(const char *n, bool ok, const char *d) { printf("%s %s %s\n", ok ? "PASS" : "FAIL", n, d); ok ? np++ : nf++; }
static bool has(const char *e) { const char *s = (const char *)glGetString(GL_EXTENSIONS); return s && strstr(s, e); }
template <class T> static T gp(const char *n) { return (T)eglGetProcAddress(n); }
static GLuint prog() {
  const char *vs = "attribute vec2 pos; void main(){ gl_Position = vec4(pos, 0.5, 1.); }";
  const char *fs = "precision mediump float; void main(){ gl_FragColor = vec4(1., 0., 0., 0.5); }";
  GLuint p = glCreateProgram();
  for (int i = 0; i < 2; i++) { GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); glShaderSource(s, 1, i ? &fs : &vs, nullptr); glCompileShader(s); glAttachShader(p, s); }
  glBindAttribLocation(p, 0, "pos"); glLinkProgram(p); return p;
}
static const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
static void draw(GLuint p) { glUseProgram(p); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad); glEnableVertexAttribArray(0); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(d, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  char dd[512]; unsigned char o[4];
  // 8x8 RGBA + depth16 FBO
  GLuint t, rb, f; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, 8, 8);
  glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rb); glViewport(0, 0, 8, 8);
  GLuint p = prog();

  if (!has("GL_QCOM_binning_control")) { printf("SKIP binning_control\n"); ns++; } else {
    GLint v[4] = {}; GLenum modes[4] = {0x8FB1, 0x8FB2, 0x8FB3, GL_DONT_CARE}; GLint init = 0; glGetIntegerv(BINNING, &init);
    for (int i = 0; i < 4; i++) { glHint(BINNING, modes[i]); glGetIntegerv(BINNING, &v[i]); }
    glHint(BINNING, GL_NICEST); GLenum bad = glGetError();
    snprintf(dd, sizeof dd, "initial=0x%x modes=0x%x,0x%x,0x%x,0x%x bad_mode_err=0x%x", init, v[0], v[1], v[2], v[3], bad);
    res("qcom_binning_control", init == GL_DONT_CARE && v[0] == 0x8FB1 && v[1] == 0x8FB2 && v[2] == 0x8FB3 && v[3] == GL_DONT_CARE && bad == GL_INVALID_ENUM, dd);
  }
  if (!has("GL_QCOM_writeonly_rendering")) { printf("SKIP writeonly_rendering\n"); ns++; } else {
    glClearColor(0, 0, 1, 1); glClearDepthf(0); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(WRITEONLY); GLboolean on = glIsEnabled(WRITEONLY);
    draw(p); glReadPixels(4, 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, o); unsigned char w[4]; memcpy(w, o, 4);
    glClearDepthf(1); glClear(GL_DEPTH_BUFFER_BIT); // ignored while write-only: depth stays 0
    glDisable(WRITEONLY);
    glClearColor(0, 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT); draw(p); glReadPixels(4, 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, o);
    glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND);
    snprintf(dd, sizeof dd, "isEnabled=%d writeonly_pixel=%d,%d,%d (want 255,0,0) after_disable=%d,%d,%d (want 0,0,255: depth 0 kept, LESS fails) err=0x%x",
             on, w[0], w[1], w[2], o[0], o[1], o[2], glGetError());
    res("qcom_writeonly_rendering", on && w[0] == 255 && w[2] == 0 && o[0] == 0 && o[2] == 255, dd);
  }
  if (!has("GL_QCOM_tiled_rendering")) { printf("SKIP tiled_rendering\n"); ns++; } else {
    auto st = gp<void (*)(GLuint, GLuint, GLuint, GLuint, GLbitfield)>("glStartTilingQCOM");
    auto en = gp<void (*)(GLbitfield)>("glEndTilingQCOM");
    GLenum e1 = 0, e2 = 0, e3 = 0;
    if (st && en) {
      en(1); e1 = glGetError();
      st(0, 0, 8, 8, 1); st(0, 0, 8, 8, 1); e2 = glGetError();
      glEnable(WRITEONLY); e3 = glGetError();
      en(1); glGetError();
    }
    // preserve colour, draw the left half inside a tile: the right half must keep the clear colour.
    glClearColor(0, 1, 0, 1); glClear(GL_COLOR_BUFFER_BIT); unsigned char l[4] = {}, r[4] = {};
    if (st && en) {
      st(0, 0, 8, 8, 0x1); glEnable(GL_SCISSOR_TEST); glScissor(0, 0, 4, 8); draw(p); glDisable(GL_SCISSOR_TEST); en(0x1);
      glReadPixels(1, 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, l); glReadPixels(6, 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, r);
    }
    snprintf(dd, sizeof dd, "entries=%d,%d end_without_start=0x%x nested=0x%x writeonly_inside=0x%x left=%d,%d right=%d,%d err=0x%x",
             st != nullptr, en != nullptr, e1, e2, e3, l[0], l[1], r[0], r[1], glGetError());
    res("qcom_tiled_rendering", st && en && e1 == GL_INVALID_OPERATION && e2 == GL_INVALID_OPERATION && e3 == GL_INVALID_OPERATION &&
        l[0] == 255 && r[1] == 255 && r[0] == 0, dd);
  }
  printf("ESEXT9 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}

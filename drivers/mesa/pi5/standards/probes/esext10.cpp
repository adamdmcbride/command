// Pi 5 standards lane: GPU check for QCOM_texture_lod_bias, QCOM_shader_framebuffer_fetch_noncoherent,
// NV_internalformat_sample_query and the string aliases ARM_rgba8, IMG_read_format, NV_texture_border_clamp.
// ES 3.0 context (sample query) plus ES 2.0 for the ES2-only aliases. Prints ESEXT10 pass=N fail=M skip=K.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstring>
#define LOD_BIAS_QCOM 0x8C96
#define FETCH_NONCOHERENT_QCOM 0x96A2
static int np, nf, ns;
static void res(const char *n, bool ok, const char *d) { printf("%s %s %s\n", ok ? "PASS" : "FAIL", n, d); ok ? np++ : nf++; }
static bool has(const char *e) { const char *s = (const char *)glGetString(GL_EXTENSIONS); return s && strstr(s, e); }
template <class T> static T gp(const char *n) { return (T)eglGetProcAddress(n); }
static EGLDisplay dpy;
static void ctx(int major) {
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, major, EGL_NONE};
  EGLContext c = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
}
static GLuint prog(const char *vs, const char *fs, char *log) {
  GLuint p = glCreateProgram(); log[0] = 0;
  for (int i = 0; i < 2; i++) {
    GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); glShaderSource(s, 1, i ? &fs : &vs, nullptr); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); if (!ok) glGetShaderInfoLog(s, 900, nullptr, log + strlen(log));
    glAttachShader(p, s);
  }
  glBindAttribLocation(p, 0, "pos"); glLinkProgram(p); GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok); return ok ? p : 0;
}
static const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(dpy, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  ctx(3);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  char log[2048], dd[2400]; unsigned char o[4];
  // QCOM_texture_lod_bias: a 2-level 2x2 texture, level 0 red and level 1 green, sampled 1:1 (lambda 0).
  // Bias +1 must pick level 1 (green); the bias reads back; LOD_BIAS (desktop enum) stays invalid in ES.
  if (!has("GL_QCOM_texture_lod_bias")) { printf("SKIP texture_lod_bias\n"); ns++; } else {
    GLuint t, f, rt; unsigned char l0[16], l1[4] = {0, 255, 0, 255};
    for (int i = 0; i < 4; i++) { l0[i * 4] = 255; l0[i * 4 + 1] = 0; l0[i * 4 + 2] = 0; l0[i * 4 + 3] = 255; }
    glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, l0); glTexImage2D(GL_TEXTURE_2D, 1, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, l1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameterf(GL_TEXTURE_2D, LOD_BIAS_QCOM, 1.0f); GLfloat b = 0; glGetTexParameterfv(GL_TEXTURE_2D, LOD_BIAS_QCOM, &b);
    GLenum e0 = glGetError(); glTexParameterf(GL_TEXTURE_2D, 0x8501, 1.0f); GLenum e1 = glGetError();
    glGenTextures(1, &rt); glBindTexture(GL_TEXTURE_2D, rt); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 2, 2);
    glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt, 0); glViewport(0, 0, 2, 2);
    GLuint p = prog("#version 300 es\nin vec2 pos; out vec2 uv; void main(){ uv = pos * .5 + .5; gl_Position = vec4(pos, 0., 1.); }",
                    "#version 300 es\nprecision mediump float; uniform sampler2D s; in vec2 uv; out vec4 c; void main(){ c = texture(s, uv); }", log);
    glBindTexture(GL_TEXTURE_2D, t); glUseProgram(p); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad); glEnableVertexAttribArray(0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, o);
    snprintf(dd, sizeof dd, "readback=%.2f err=0x%x desktop_enum_err=0x%x (want 0x500) pixel=%d,%d (want 0,255) %s", b, e0, e1, o[0], o[1], log);
    res("qcom_texture_lod_bias", b == 1.0f && !e0 && e1 == GL_INVALID_ENUM && o[1] == 255 && o[0] == 0, dd);
  }
  if (!has("GL_QCOM_shader_framebuffer_fetch_noncoherent")) { printf("SKIP fetch_noncoherent\n"); ns++; } else {
    auto bar = gp<void (*)(void)>("glFramebufferFetchBarrierQCOM");
    GLboolean d0 = glIsEnabled(FETCH_NONCOHERENT_QCOM); glEnable(FETCH_NONCOHERENT_QCOM); GLint g = 0; glGetIntegerv(FETCH_NONCOHERENT_QCOM, &g);
    if (bar) bar(); glDisable(FETCH_NONCOHERENT_QCOM);
    snprintf(dd, sizeof dd, "entry=%d default=%d enabled_get=%d err=0x%x", bar != nullptr, d0, g, glGetError());
    res("qcom_fetch_noncoherent", bar && !d0 && g == 1 && !glGetError(), dd);
  }
  if (!has("GL_NV_internalformat_sample_query")) { printf("SKIP internalformat_sample_query\n"); ns++; } else {
    auto q = gp<void (*)(GLenum, GLenum, GLsizei, GLenum, GLsizei, GLint *)>("glGetInternalformatSampleivNV");
    GLint m = -1, sx = -1, cf = -1;
    if (q) { q(GL_RENDERBUFFER, GL_RGBA8, 4, 0x9371, 1, &m); q(GL_RENDERBUFFER, GL_RGBA8, 4, 0x9372, 1, &sx); q(GL_RENDERBUFFER, GL_RGBA8, 4, 0x9374, 1, &cf); }
    GLenum e0 = glGetError(); if (q) q(GL_RENDERBUFFER, GL_RGBA8, 3, 0x9371, 1, &m); GLenum e1 = glGetError();
    if (q) q(GL_TEXTURE_2D, GL_RGBA8, 4, 0x9371, 1, &m); GLenum e2 = glGetError();
    snprintf(dd, sizeof dd, "entry=%d multisamples=%d scale_x=%d conformant=%d err=0x%x samples3=0x%x (want 0x502) bad_target=0x%x (want 0x500)",
             q != nullptr, m, sx, cf, e0, e1, e2);
    res("nv_internalformat_sample_query", q && sx == 1 && cf == 1 && !e0 && e1 == GL_INVALID_OPERATION && e2 == GL_INVALID_ENUM, dd);
  }
  ctx(2);
  {
    bool a = has("GL_ARM_rgba8"), i = has("GL_IMG_read_format"), b = has("GL_NV_texture_border_clamp");
    // ARM_rgba8: RGBA8_OES renderbuffer; IMG_read_format: BGRA read; NV_texture_border_clamp: CLAMP_TO_BORDER + border colour.
    GLuint rb, f; glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb); glRenderbufferStorage(GL_RENDERBUFFER, 0x8058, 2, 2);
    glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER); glClearColor(1, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    glReadPixels(0, 0, 1, 1, 0x80E1, GL_UNSIGNED_BYTE, o); GLenum re = glGetError(); // GL_BGRA_IMG
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812D);
    float bc[4] = {0, 1, 0, 1}, bo[4] = {}; glTexParameterfv(GL_TEXTURE_2D, 0x1004, bc); glGetTexParameterfv(GL_TEXTURE_2D, 0x1004, bo); GLenum be = glGetError();
    snprintf(dd, sizeof dd, "strings=%d,%d,%d rgba8_status=0x%x bgra_read=%d,%d,%d err=0x%x border=%.0f,%.0f err=0x%x", a, i, b, st, o[0], o[1], o[2], re, bo[0], bo[1], be);
    res("string_aliases", a && i && b && st == GL_FRAMEBUFFER_COMPLETE && o[2] == 255 && o[0] == 0 && !re && bo[1] == 1 && !be, dd);
  }
  printf("ESEXT10 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}

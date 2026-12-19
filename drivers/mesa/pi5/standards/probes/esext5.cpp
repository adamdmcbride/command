// Pi 5 standards lane: GPU checks for NV_copy_buffer, NV_framebuffer_blit, NV_framebuffer_multisample, NV_instanced_arrays and
// NV_non_square_matrices through their NV entry points, ES 2 context, GLSL ES 1.00. Prints ESEXT5 pass=N fail=M skip=K.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstring>
#include <vector>
static int np, nf, ns;
static void res(const char *n, bool ok, const char *d) { printf("%s %s %s\n", ok ? "PASS" : "FAIL", n, d); ok ? np++ : nf++; }
static bool has(const char *e) { const char *s = (const char *)glGetString(GL_EXTENSIONS); return s && strstr(s, e); }
template <class T> static T gp(const char *n) { return (T)eglGetProcAddress(n); }
static GLuint prog(const char *vs, const char *fs, char *log) {
  GLuint p = glCreateProgram(); log[0] = 0;
  for (int i = 0; i < 2; i++) {
    GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); glShaderSource(s, 1, i ? &fs : &vs, nullptr); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); if (!ok) glGetShaderInfoLog(s, 900, nullptr, log + strlen(log));
    glAttachShader(p, s);
  }
  glBindAttribLocation(p, 0, "pos"); glLinkProgram(p); GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok); return ok ? p : 0;
}
static GLuint target(int w, int h) {
  GLuint t, f; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
  glViewport(0, 0, w, h); return f;
}
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(d, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  char log[2048], dd[2400]; unsigned char o[16];

  if (!has("GL_NV_copy_buffer")) { printf("SKIP copy_buffer\n"); ns++; } else {
    auto cp = gp<void (*)(GLenum, GLenum, GLintptr, GLintptr, GLsizeiptr)>("glCopyBufferSubDataNV");
    GLuint b[2]; glGenBuffers(2, b); unsigned char src[64]; for (int i = 0; i < 64; i++) src[i] = i * 3;
    glBindBuffer(GL_COPY_READ_BUFFER, b[0]); glBufferData(GL_COPY_READ_BUFFER, 64, src, GL_STATIC_DRAW);
    glBindBuffer(GL_COPY_WRITE_BUFFER, b[1]); glBufferData(GL_COPY_WRITE_BUFFER, 64, nullptr, GL_STATIC_DRAW);
    if (cp) cp(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 16, 8, 32);
    auto *m = (unsigned char *)glMapBufferRange(GL_COPY_WRITE_BUFFER, 0, 64, GL_MAP_READ_BIT); int bad = 0;
    for (int i = 0; m && i < 32; i++) bad += m[8 + i] != src[16 + i];
    if (m) glUnmapBuffer(GL_COPY_WRITE_BUFFER);
    snprintf(dd, sizeof dd, "entry=%d bad=%d err=0x%x", cp != nullptr, bad, glGetError()); res("nv_copy_buffer", cp && m && !bad, dd);
  }

  if (!has("GL_NV_framebuffer_blit") || !has("GL_NV_framebuffer_multisample")) { printf("SKIP framebuffer_blit/multisample\n"); ns++; } else {
    auto rbms = gp<void (*)(GLenum, GLsizei, GLenum, GLsizei, GLsizei)>("glRenderbufferStorageMultisampleNV");
    auto blit = gp<void (*)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)>("glBlitFramebufferNV");
    GLuint rb, ms; glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb);
    if (rbms) rbms(GL_RENDERBUFFER, 4, GL_RGBA8, 8, 8);
    GLint samples = 0; glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &samples);
    glGenFramebuffers(1, &ms); glBindFramebuffer(GL_FRAMEBUFFER, ms); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    glViewport(0, 0, 8, 8); glClearColor(0, 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT);
    GLuint rt = target(8, 8); glClearColor(1, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, ms); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, rt);
    if (blit) blit(0, 0, 8, 8, 0, 0, 8, 8, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, rt); glReadPixels(4, 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, o);
    snprintf(dd, sizeof dd, "entries=%d,%d samples=%d resolved=%d,%d,%d err=0x%x", rbms != nullptr, blit != nullptr, samples, o[0], o[1], o[2], glGetError());
    res("nv_framebuffer_multisample_blit", rbms && blit && samples >= 4 && o[2] > 250 && o[0] < 5, dd);
  }

  if (!has("GL_NV_instanced_arrays")) { printf("SKIP instanced_arrays\n"); ns++; } else {
    auto div = gp<void (*)(GLuint, GLuint)>("glVertexAttribDivisorNV");
    target(4, 1); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    // One point per instance: attribute 1 (x position) advances once per instance through the divisor.
    GLuint p = prog("attribute vec2 pos; attribute float ix; void main(){ gl_Position = vec4(ix + pos.x, 0., 0., 1.); gl_PointSize = 1.; }",
                    "precision mediump float; void main(){ gl_FragColor = vec4(0.,1.,0.,1.); }", log);
    glBindAttribLocation(p, 1, "ix"); glLinkProgram(p); glUseProgram(p);
    static const float pos[] = {0, 0}; static const float ix[] = {-0.75f, -0.25f, 0.25f, 0.75f};
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos); glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 0, ix); glEnableVertexAttribArray(1);
    if (div) div(1, 1); glDrawArraysInstanced(GL_POINTS, 0, 1, 4); if (div) div(1, 0); glDisableVertexAttribArray(1);
    glReadPixels(0, 0, 4, 1, GL_RGBA, GL_UNSIGNED_BYTE, o); int lit = 0; for (int i = 0; i < 4; i++) lit += o[i * 4 + 1] > 250;
    snprintf(dd, sizeof dd, "entry=%d lit=%d/4 err=0x%x %s", div != nullptr, lit, glGetError(), log); res("nv_instanced_arrays", div && lit == 4, dd);
  }

  if (!has("GL_NV_non_square_matrices")) { printf("SKIP non_square_matrices\n"); ns++; } else {
    auto u2x3 = gp<void (*)(GLint, GLsizei, GLboolean, const GLfloat *)>("glUniformMatrix2x3fvNV");
    auto u3x4 = gp<void (*)(GLint, GLsizei, GLboolean, const GLfloat *)>("glUniformMatrix3x4fvNV");
    target(1, 1);
    GLuint p = prog("attribute vec2 pos; void main(){ gl_Position = vec4(pos,0.,1.); }",
                    "#extension GL_NV_non_square_matrices : require\nprecision highp float; uniform mat2x3 a; uniform mat3x4 b;\n"
                    "void main(){ vec3 v = a * vec2(1., 1.); vec4 w = b * vec3(1., 0., 0.); mat2x3 c = matrixCompMult(a, mat2x3(2.));\n"
                    "  gl_FragColor = vec4(v.x, w.w, c[1][2] * 0.5, 1.); }", log);
    // a columns (0.1,0.2,0.3) (0.2,0.1,0.4): a*(1,1) = (0.3,0.3,0.7); b col0 = (0,0,0,0.6); c[1][2] = 0.8 -> 0.4
    float A[6] = {0.1f, 0.2f, 0.3f, 0.2f, 0.1f, 0.4f}, B[12] = {0, 0, 0, 0.6f, 0, 0, 0, 0, 0, 0, 0, 0};
    if (p && u2x3 && u3x4) {
      glUseProgram(p); u2x3(glGetUniformLocation(p, "a"), 1, GL_FALSE, A); u3x4(glGetUniformLocation(p, "b"), 1, GL_FALSE, B);
      static const float q[] = {-1, -1, 1, -1, -1, 1, 1, 1}; glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, q); glEnableVertexAttribArray(0);
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, o);
    }
    auto near = [](int v, float want) { int w = (int)(want * 255 + 0.5f); return v >= w - 2 && v <= w + 2; };
    snprintf(dd, sizeof dd, "entries=%d,%d pixel=%d,%d,%d (want 77,153,102) err=0x%x %s", u2x3 != nullptr, u3x4 != nullptr, o[0], o[1], o[2], glGetError(), log);
    res("nv_non_square_matrices", p && u2x3 && u3x4 && near(o[0], 0.3f) && near(o[1], 0.6f) && near(o[2], 0.4f), dd);
  }
  printf("ESEXT5 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}

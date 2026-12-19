// Pi 5 standards lane: GPU check for NV_draw_instanced (glDrawArraysInstancedNV / glDrawElementsInstancedNV and
// gl_InstanceIDNV), ES 2 context, GLSL ES 1.00. Prints ESEXT6 pass=N fail=M skip=K.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstring>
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
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(d, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  char log[2048], dd[2400]; unsigned char o[16];
  if (!has("GL_NV_draw_instanced")) { printf("SKIP draw_instanced\n"); ns++; } else {
    auto da = gp<void (*)(GLenum, GLint, GLsizei, GLsizei)>("glDrawArraysInstancedNV");
    auto de = gp<void (*)(GLenum, GLsizei, GLenum, const void *, GLsizei)>("glDrawElementsInstancedNV");
    GLuint t, f; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
    glViewport(0, 0, 4, 1);
    // One point per instance, placed at pixel gl_InstanceIDNV.
    GLuint p = prog("#extension GL_NV_draw_instanced : require\nattribute vec2 pos;\n"
                    "void main(){ gl_Position = vec4(-0.75 + 0.5 * float(gl_InstanceIDNV) + pos.x, 0., 0., 1.); gl_PointSize = 1.; }",
                    "precision mediump float; void main(){ gl_FragColor = vec4(0.,1.,0.,1.); }", log);
    static const float pos[] = {0, 0}; static const GLushort idx[] = {0};
    int lit[2] = {0, 0};
    for (int k = 0; p && k < 2; k++) {
      glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); glUseProgram(p);
      glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos); glEnableVertexAttribArray(0);
      if (k == 0 && da) da(GL_POINTS, 0, 1, 4);
      if (k == 1 && de) de(GL_POINTS, 1, GL_UNSIGNED_SHORT, idx, 4);
      glReadPixels(0, 0, 4, 1, GL_RGBA, GL_UNSIGNED_BYTE, o); for (int i = 0; i < 4; i++) lit[k] += o[i * 4 + 1] > 250;
    }
    snprintf(dd, sizeof dd, "entries=%d,%d arrays_lit=%d/4 elements_lit=%d/4 err=0x%x %s", da != nullptr, de != nullptr, lit[0], lit[1], glGetError(), log);
    res("nv_draw_instanced", p && da && de && lit[0] == 4 && lit[1] == 4, dd);
  }
  printf("ESEXT6 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}

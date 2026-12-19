// Pi 5 standards lane: GPU check for EXT_texture_format_sRGB_override (ES 3.0).
// Samples RGBA8 / RG8 / R8 textures (value 128) with the override off and on, and with SKIP_DECODE.
// Prints SRGBOV pass=N fail=M.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstdlib>
static int np, nf;
static void res(const char *n, bool ok, const char *d) { printf("%s %s %s\n", ok ? "PASS" : "FAIL", n, d); ok ? np++ : nf++; }
static bool has(const char *e) {
  GLint n = 0; glGetIntegerv(GL_NUM_EXTENSIONS, &n);
  for (GLint i = 0; i < n; i++) if (!strcmp((const char *)glGetStringi(GL_EXTENSIONS, i), e)) return true;
  return false;
}
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(d, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
  eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s\n", glGetString(GL_RENDERER));
  if (!has("GL_EXT_texture_format_sRGB_override")) { printf("SKIP not exposed\nSRGBOV pass=0 fail=0\n"); return 0; }
  const GLenum OV = 0x8FBF;
  GLuint rt, fb; glGenTextures(1, &rt); glBindTexture(GL_TEXTURE_2D, rt); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 1, 1);
  glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt, 0); glViewport(0, 0, 1, 1);
  const char *vs = "#version 300 es\nvoid main(){ vec2 p = vec2(gl_VertexID&1, gl_VertexID>>1)*4.-1.; gl_Position = vec4(p,0.,1.); }";
  const char *fs = "#version 300 es\nprecision highp float; uniform sampler2D t; out vec4 o; void main(){ o = texture(t, vec2(.5)); }";
  GLuint p = glCreateProgram();
  for (int i = 0; i < 2; i++) { GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); glShaderSource(s, 1, i ? &fs : &vs, nullptr); glCompileShader(s); glAttachShader(p, s); }
  glLinkProgram(p); glUseProgram(p);
  struct F { const char *n; GLenum ifmt, fmt; int comps; } fm[] = {{"rgba8", GL_RGBA8, GL_RGBA, 4}, {"rg8", GL_RG8, GL_RG, 2}, {"r8", GL_R8, GL_RED, 1}};
  const int lin = 128, dec = (int)lrintf(255.f * powf((128 / 255.f + 0.055f) / 1.055f, 2.4f));  // 55
  for (auto &f : fm) {
    GLuint t; glGenTextures(1, &t); glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, t);
    unsigned char px[4] = {128, 128, 128, 128};
    glTexStorage2D(GL_TEXTURE_2D, 1, f.ifmt, 1, 1); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, f.fmt, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    auto draw = [&]() { unsigned char o[4]; glDrawArrays(GL_TRIANGLES, 0, 3); glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, o); return (int)o[0]; };
    GLint q = -1; glGetTexParameteriv(GL_TEXTURE_2D, OV, &q);
    int off = draw();
    glTexParameteri(GL_TEXTURE_2D, OV, GL_SRGB); GLint q2 = -1; glGetTexParameteriv(GL_TEXTURE_2D, OV, &q2);
    int on = draw();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SRGB_DECODE_EXT, GL_SKIP_DECODE_EXT); int skip = draw();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SRGB_DECODE_EXT, GL_DECODE_EXT);
    glTexParameteri(GL_TEXTURE_2D, OV, GL_NONE); int back = draw();
    GLenum e0 = glGetError(); glTexParameteri(GL_TEXTURE_2D, OV, GL_RGBA); GLenum bad = glGetError();
    char dd[200]; snprintf(dd, sizeof dd, "default=0x%x set=0x%x off=%d on=%d(want %d) skip_decode=%d back=%d err=0x%x bad_value_err=0x%x", q, q2, off, on, dec, skip, back, e0, bad);
    char n[64]; snprintf(n, sizeof n, "srgb_override.%s", f.n);
    res(n, q == GL_NONE && q2 == GL_SRGB && abs(off - lin) <= 1 && abs(on - dec) <= 1 && abs(skip - lin) <= 1 && abs(back - lin) <= 1 && !e0 && bad == GL_INVALID_ENUM, dd);
    glDeleteTextures(1, &t);
  }
  printf("SRGBOV pass=%d fail=%d\n", np, nf);
  return nf ? 1 : 0;
}

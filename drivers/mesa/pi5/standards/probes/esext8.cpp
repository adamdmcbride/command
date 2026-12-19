// Pi 5 standards lane: GPU check for NV_texture_array and NV_shadow_samplers_array on an ES 2.0 context, GLSL ES 1.00.
// TexImage3DNV / TexSubImage3DNV build a 3-layer RGBA array; texture2DArrayNV and texture2DArrayLodNV read layer 1;
// FramebufferTextureLayerNV renders into layer 2; the gets (binding, max layers) answer in ES2. A 3-layer DEPTH16
// array with compare mode is read by shadow2DArrayNV. Prints ESEXT8 pass=N fail=M skip=K.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstring>
#ifndef GL_TEXTURE_2D_ARRAY_NV
#define GL_TEXTURE_2D_ARRAY_NV 0x8C1A
#define GL_TEXTURE_BINDING_2D_ARRAY_NV 0x8C1D
#define GL_MAX_ARRAY_TEXTURE_LAYERS_NV 0x88FF
#endif
#define GL_TEXTURE_COMPARE_MODE_ 0x884C
#define GL_COMPARE_REF_TO_TEXTURE_ 0x884E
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
static const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
static void draw(GLuint p) {
  glUseProgram(p); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad); glEnableVertexAttribArray(0); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
static GLuint rt() {
  GLuint t, f; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
  glViewport(0, 0, 1, 1); return f;
}
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(d, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  char log[2048], dd[2400]; unsigned char o[4];
  if (!has("GL_NV_texture_array")) { printf("SKIP texture_array\n"); ns++; } else {
    auto ti3 = gp<void (*)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)>("glTexImage3DNV");
    auto ts3 = gp<void (*)(GLenum, GLint, GLint, GLint, GLint, GLsizei, GLsizei, GLsizei, GLenum, GLenum, const void *)>("glTexSubImage3DNV");
    auto ftl = gp<void (*)(GLenum, GLenum, GLuint, GLint, GLint)>("glFramebufferTextureLayerNV");
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D_ARRAY_NV, t);
    unsigned char px[3][4] = {{10, 20, 30, 255}, {200, 100, 50, 255}, {0, 0, 0, 255}};
    if (ti3) ti3(GL_TEXTURE_2D_ARRAY_NV, 0, GL_RGBA, 1, 1, 3, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    if (ts3) ts3(GL_TEXTURE_2D_ARRAY_NV, 0, 0, 0, 0, 1, 1, 3, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D_ARRAY_NV, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D_ARRAY_NV, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    GLint bind = 0, maxl = 0; glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY_NV, &bind); glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS_NV, &maxl);
    GLenum ge = glGetError();
    snprintf(dd, sizeof dd, "entries=%d,%d,%d binding=%d (want %u) max_layers=%d err=0x%x", ti3 != nullptr, ts3 != nullptr, ftl != nullptr, bind, t, maxl, ge);
    res("nv_texture_array_api", ti3 && ts3 && ftl && bind == (GLint)t && maxl >= 64 && !ge, dd);

    const char *vs = "attribute vec2 pos; void main(){ gl_Position = vec4(pos, 0., 1.); }";
    GLuint p = prog(vs, "#extension GL_NV_texture_array : require\nprecision mediump float; uniform sampler2DArrayNV s;\n"
                        "void main(){ gl_FragColor = 0.5 * texture2DArrayNV(s, vec3(.5, .5, 1.)) + 0.5 * texture2DArrayLodNV(s, vec3(.5, .5, 1.), 0.); }", log);
    GLint ty = 0; char nm[64]; GLint sz; GLsizei ln;
    if (p) { glGetActiveUniform(p, 0, sizeof nm, &ln, &sz, (GLenum *)&ty, nm); rt(); glBindTexture(GL_TEXTURE_2D_ARRAY_NV, t); draw(p); glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, o); }
    bool ok = p && o[0] >= 198 && o[0] <= 202 && o[1] >= 98 && o[1] <= 102 && o[2] >= 48 && o[2] <= 52 && ty == 0x8DC1;
    snprintf(dd, sizeof dd, "pixel=%d,%d,%d (want 200,100,50) uniform_type=0x%x err=0x%x %s", o[0], o[1], o[2], ty, glGetError(), log);
    res("nv_texture_array_sample", ok, dd);

    GLuint f; glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f);
    if (ftl) ftl(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, t, 0, 2);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER); glClearColor(0, 1, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    if (ftl) ftl(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, t, 0, 1); glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, o);
    unsigned char l1[4]; memcpy(l1, o, 4);
    if (ftl) ftl(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, t, 0, 2); glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, o);
    snprintf(dd, sizeof dd, "status=0x%x layer2=%d,%d,%d layer1=%d,%d,%d err=0x%x", st, o[0], o[1], o[2], l1[0], l1[1], l1[2], glGetError());
    res("nv_texture_array_render_layer", st == GL_FRAMEBUFFER_COMPLETE && o[1] == 255 && !o[0] && l1[0] == 200, dd);
  }
  if (!has("GL_NV_shadow_samplers_array")) { printf("SKIP shadow_samplers_array\n"); ns++; } else {
    auto ti3 = gp<void (*)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)>("glTexImage3DNV");
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D_ARRAY_NV, t);
    unsigned short dep[3] = {16384, 49152, 32768}; // 0.25, 0.75, 0.5
    if (ti3) ti3(GL_TEXTURE_2D_ARRAY_NV, 0, GL_DEPTH_COMPONENT, 1, 1, 3, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, dep);
    glTexParameteri(GL_TEXTURE_2D_ARRAY_NV, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D_ARRAY_NV, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY_NV, GL_TEXTURE_COMPARE_MODE_, GL_COMPARE_REF_TO_TEXTURE_); glTexParameteri(GL_TEXTURE_2D_ARRAY_NV, 0x884D, GL_LEQUAL);
    // layer 1 holds 0.75: ref 0.5 <= 0.75 -> 1; layer 0 holds 0.25: ref 0.5 <= 0.25 -> 0.
    GLuint p = prog("attribute vec2 pos; void main(){ gl_Position = vec4(pos, 0., 1.); }",
                    "#extension GL_NV_texture_array : enable\n#extension GL_NV_shadow_samplers_array : require\nprecision mediump float;\n"
                    "uniform sampler2DArrayShadowNV s;\n"
                    "void main(){ gl_FragColor = vec4(shadow2DArrayNV(s, vec4(.5, .5, 1., .5)), shadow2DArrayNV(s, vec4(.5, .5, 0., .5)), 0., 1.); }", log);
    GLint ty = 0; char nm[64]; GLint sz; GLsizei ln;
    if (p) { glGetActiveUniform(p, 0, sizeof nm, &ln, &sz, (GLenum *)&ty, nm); rt(); glBindTexture(GL_TEXTURE_2D_ARRAY_NV, t); draw(p); glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, o); }
    snprintf(dd, sizeof dd, "pixel=%d,%d (want 255,0) uniform_type=0x%x err=0x%x %s", o[0], o[1], ty, glGetError(), log);
    res("nv_shadow_samplers_array", p && o[0] == 255 && o[1] == 0 && ty == 0x8DC4, dd);
  }
  printf("ESEXT8 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}

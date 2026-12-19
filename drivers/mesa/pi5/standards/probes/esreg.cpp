// SPDX-License-Identifier: MIT
// esreg: checks the ES/EGL extensions added by esreg.patch and oomfault.patch (and, when a kit has them,
// the GL lane's INTEL_blackhole_render and MESA_texture_const_bandwidth) on a surfaceless
// ES 3.2 context. One "CHECK name PASS|FAIL detail" line per check, then "ESREG pass=N fail=M".
//   esreg            all checks
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#ifndef GL_BLACKHOLE_RENDER_INTEL
#define GL_BLACKHOLE_RENDER_INTEL 0x83FC
#endif
#ifndef GL_STENCIL_INDEX1_OES
#define GL_STENCIL_INDEX1_OES 0x8D46
#endif
#ifndef GL_STENCIL_INDEX4_OES
#define GL_STENCIL_INDEX4_OES 0x8D47
#endif
#ifndef GL_TIME_ELAPSED_EXT
#define GL_TIME_ELAPSED_EXT 0x88BF
#endif
#ifndef EGL_CONTEXT_PRIORITY_LEVEL_IMG
#define EGL_CONTEXT_PRIORITY_LEVEL_IMG 0x3100
#define EGL_CONTEXT_PRIORITY_HIGH_IMG 0x3101
#define EGL_CONTEXT_PRIORITY_MEDIUM_IMG 0x3102
#endif

static int pass_n, fail_n;
static void check(const char *name, bool ok, const char *fmt = "", ...)
{
  char buf[256];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  printf("CHECK %s %s %s\n", name, ok ? "PASS" : "FAIL", buf);
  (ok ? pass_n : fail_n)++;
}

static bool has_ext(const char *e)
{
  GLint n = 0;
  glGetIntegerv(GL_NUM_EXTENSIONS, &n);
  for (int i = 0; i < n; i++)
    if (!strcmp((const char *)glGetStringi(GL_EXTENSIONS, i), e)) return true;
  return false;
}

static GLuint shader(GLenum type, const char *src, std::string *log = nullptr)
{
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char l[1024] = {};
    glGetShaderInfoLog(s, sizeof l, nullptr, l);
    if (log) *log = l;
    glDeleteShader(s);
    return 0;
  }
  return s;
}

static GLuint program(const char *vs, const char *fs, std::string *log = nullptr)
{
  GLuint v = shader(GL_VERTEX_SHADER, vs, log), f = shader(GL_FRAGMENT_SHADER, fs, log);
  if (!v || !f) return 0;
  GLuint p = glCreateProgram();
  glAttachShader(p, v);
  glAttachShader(p, f);
  glBindAttribLocation(p, 0, "pos");
  glLinkProgram(p);
  GLint ok = 0;
  glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) {
    char l[1024] = {};
    glGetProgramInfoLog(p, sizeof l, nullptr, l);
    if (log) *log = l;
    return 0;
  }
  return p;
}

// 64x64 RGBA8 colour FBO.
struct Fbo {
  GLuint fb = 0, tex = 0;
  Fbo()
  {
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 64, 64);
    glGenFramebuffers(1, &fb);
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glViewport(0, 0, 64, 64);
  }
  ~Fbo()
  {
    glDeleteFramebuffers(1, &fb);
    glDeleteTextures(1, &tex);
  }
};

static void px(int x, int y, unsigned char out[4])
{
  glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out);
}

static void quad()
{
  static const float v[] = {-1, -1, 1, -1, -1, 1, 1, 1};
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, v);
  glEnableVertexAttribArray(0);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static const char *vs100 = "attribute vec2 pos; varying vec2 uv; void main(){ uv = pos*0.5+0.5; gl_Position = vec4(pos,0.0,1.0); }";

// EXT_shader_texture_lod: each mip level of an 8x8 texture has its own colour; LodEXT(1.0) and a
// gradient that selects level 2 must pick those levels.
static void t_texture_lod()
{
  bool ext = has_ext("GL_EXT_shader_texture_lod");
  GLuint t;
  glGenTextures(1, &t);
  glBindTexture(GL_TEXTURE_2D, t);
  glTexStorage2D(GL_TEXTURE_2D, 4, GL_RGBA8, 8, 8);
  const unsigned char col[4][4] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {255, 255, 0, 255}};
  for (int l = 0; l < 4; l++) {
    int s = 8 >> l;
    std::vector<unsigned char> d(s * s * 4);
    for (int i = 0; i < s * s; i++) memcpy(&d[i * 4], col[l], 4);
    glTexSubImage2D(GL_TEXTURE_2D, l, 0, 0, s, s, GL_RGBA, GL_UNSIGNED_BYTE, d.data());
  }
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  const char *fs[2] = {
      "#extension GL_EXT_shader_texture_lod : require\nprecision mediump float; varying vec2 uv; uniform sampler2D s;"
      "void main(){ gl_FragColor = 0.5*texture2DLodEXT(s, uv, 1.0) + 0.5*texture2DProjLodEXT(s, vec3(uv, 1.0), 1.0); }",
      "#extension GL_EXT_shader_texture_lod : require\nprecision mediump float; varying vec2 uv; uniform sampler2D s;"
      "void main(){ gl_FragColor = texture2DGradEXT(s, uv, vec2(4.0/8.0, 0.0), vec2(0.0, 4.0/8.0)); }"};
  const unsigned char want[2][4] = {{0, 255, 0, 255}, {0, 0, 255, 255}};
  const char *names[2] = {"texture_lod.lod", "texture_lod.grad"};
  for (int k = 0; k < 2; k++) {
    std::string log;
    GLuint p = program(vs100, fs[k], &log);
    if (!p) { check(names[k], false, "ext=%d compile: %.120s", ext, log.c_str()); continue; }
    Fbo f;
    glUseProgram(p);
    glBindTexture(GL_TEXTURE_2D, t);
    quad();
    unsigned char c[4];
    px(32, 32, c);
    bool ok = ext && abs(c[0] - want[k][0]) < 3 && abs(c[1] - want[k][1]) < 3 && abs(c[2] - want[k][2]) < 3;
    check(names[k], ok, "ext=%d got %d,%d,%d,%d", ext, c[0], c[1], c[2], c[3]);
    glDeleteProgram(p);
  }
  // Every EXT entry point, including the cube forms, must compile.
  std::string log;
  GLuint p2 = program(vs100,
                      "#extension GL_EXT_shader_texture_lod : require\nprecision mediump float; uniform samplerCube c; uniform sampler2D s;"
                      "void main(){ gl_FragColor = textureCubeLodEXT(c, vec3(1.0,0.0,0.0), 0.0) + textureCubeGradEXT(c, vec3(1.0,0.0,0.0), vec3(0.0), vec3(0.0)) + texture2DProjGradEXT(s, vec4(0.0,0.0,0.0,1.0), vec2(0.0), vec2(0.0)); }",
                      &log);
  check("texture_lod.compile_all", ext && p2, "%.120s", p2 ? "" : log.c_str());
  glDeleteTextures(1, &t);
}

// EXT_shader_non_constant_global_initializers: a global initialised from a uniform.
static void t_nonconst_global()
{
  bool ext = has_ext("GL_EXT_shader_non_constant_global_initializers");
  std::string log;
  GLuint p = program("#version 300 es\nin vec2 pos; void main(){ gl_Position = vec4(pos,0.0,1.0); }",
                     "#version 300 es\n#extension GL_EXT_shader_non_constant_global_initializers : require\n"
                     "precision mediump float; uniform float u; float g = u * 2.0; out vec4 o;"
                     "void main(){ o = vec4(g, 1.0 - g, 0.0, 1.0); }",
                     &log);
  if (!p) { check("nonconst_global", false, "ext=%d %.120s", ext, log.c_str()); return; }
  Fbo f;
  glUseProgram(p);
  glUniform1f(glGetUniformLocation(p, "u"), 0.25f);
  quad();
  unsigned char c[4];
  px(5, 5, c);
  check("nonconst_global", ext && abs(c[0] - 128) < 3 && abs(c[1] - 127) < 3, "got %d,%d", c[0], c[1]);
  glDeleteProgram(p);
}

// OES_fragment_precision_high: string, macro and a highp fragment shader.
static void t_precision_high()
{
  bool ext = has_ext("GL_OES_fragment_precision_high");
  GLuint s = shader(GL_FRAGMENT_SHADER,
                    "#ifndef GL_FRAGMENT_PRECISION_HIGH\n#error no highp\n#endif\nprecision highp float; void main(){ gl_FragColor = vec4(1.0); }");
  check("precision_high", ext && s, "ext=%d compiled=%d", ext, s != 0);
}

// OES_stencil1 / OES_stencil4: renderbuffers allocate (8 bits allowed) and the stencil test works.
static void t_stencil(GLenum fmt, const char *name, const char *extname)
{
  bool ext = has_ext(extname);
  Fbo f;
  GLuint rb;
  glGenRenderbuffers(1, &rb);
  glBindRenderbuffer(GL_RENDERBUFFER, rb);
  while (glGetError()) {}
  glRenderbufferStorage(GL_RENDERBUFFER, fmt, 64, 64);
  GLenum err = glGetError();
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb);
  GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
  GLint bits = 0;
  glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_STENCIL_SIZE, &bits);
  bool drew = false;
  if (st == GL_FRAMEBUFFER_COMPLETE) {
    GLuint p = program("#version 300 es\nin vec2 pos; void main(){ gl_Position = vec4(pos,0.0,1.0); }",
                       "#version 300 es\nprecision mediump float; uniform vec4 c; out vec4 o; void main(){ o = c; }");
    glUseProgram(p);
    glClearColor(0, 0, 0, 1);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glEnable(GL_STENCIL_TEST);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, 32, 64);
    glStencilFunc(GL_ALWAYS, 1, 1);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glUniform4f(glGetUniformLocation(p, "c"), 0, 0, 1, 1);
    quad();
    glDisable(GL_SCISSOR_TEST);
    glStencilFunc(GL_EQUAL, 1, 1);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glUniform4f(glGetUniformLocation(p, "c"), 1, 0, 0, 1);
    quad();
    glDisable(GL_STENCIL_TEST);
    unsigned char a[4], b[4];
    px(10, 10, a);
    px(50, 10, b);
    drew = a[0] == 255 && a[2] == 0 && b[0] == 0 && b[2] == 0;
    glDeleteProgram(p);
  }
  check(name, ext && !err && st == GL_FRAMEBUFFER_COMPLETE && bits >= 1 && drew,
        "ext=%d err=0x%x status=0x%x bits=%d drew=%d", ext, err, st, bits, drew);
  glDeleteRenderbuffers(1, &rb);
}

// INTEL_blackhole_render: draws, clears, blits and compute leave the targets alone while enabled;
// texture uploads still happen; rendering works again once disabled.
static void t_blackhole()
{
  bool ext = has_ext("GL_INTEL_blackhole_render");
  if (!ext) { printf("CHECK blackhole SKIP not exposed (the GL lane's 0007-small-extensions owns it)\n"); return; }
  GLuint p = program("#version 300 es\nin vec2 pos; void main(){ gl_Position = vec4(pos,0.0,1.0); }",
                     "#version 300 es\n#ifndef GL_INTEL_blackhole_render\n#error no define\n#endif\nprecision mediump float; out vec4 o; void main(){ o = vec4(0.0,1.0,0.0,1.0); }");
  check("blackhole.glsl_define", ext && p, "ext=%d", ext);
  Fbo f, g;
  glBindFramebuffer(GL_FRAMEBUFFER, f.fb);
  glClearColor(1, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  // Source for the blit: blue.
  glBindFramebuffer(GL_FRAMEBUFFER, g.fb);
  glClearColor(0, 0, 1, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  // Compute target.
  GLuint ssbo;
  glGenBuffers(1, &ssbo);
  glBindBuffer(GL_SHADER_STORAGE_BUFFER, ssbo);
  unsigned zero = 7;
  glBufferData(GL_SHADER_STORAGE_BUFFER, 4, &zero, GL_DYNAMIC_COPY);
  glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, ssbo);
  GLuint cs = shader(GL_COMPUTE_SHADER, "#version 310 es\nlayout(local_size_x=1) in; layout(std430, binding=0) buffer B { uint v; }; void main(){ v = 42u; }");
  GLuint cp = glCreateProgram();
  glAttachShader(cp, cs);
  glLinkProgram(cp);

  while (glGetError()) {}
  glEnable(GL_BLACKHOLE_RENDER_INTEL);
  GLboolean on = glIsEnabled(GL_BLACKHOLE_RENDER_INTEL);
  glBindFramebuffer(GL_FRAMEBUFFER, f.fb);
  glUseProgram(p);
  quad();                                   // green draw
  glClearColor(1, 1, 1, 1);
  glClear(GL_COLOR_BUFFER_BIT);             // white clear
  glBindFramebuffer(GL_READ_FRAMEBUFFER, g.fb);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, f.fb);
  glBlitFramebuffer(0, 0, 64, 64, 0, 0, 64, 64, GL_COLOR_BUFFER_BIT, GL_NEAREST);  // blue blit
  glUseProgram(cp);
  glDispatchCompute(1, 1, 1);
  glMemoryBarrier(GL_ALL_BARRIER_BITS);
  // An upload is not a rendering command: it must land.
  GLuint up;
  glGenTextures(1, &up);
  glBindTexture(GL_TEXTURE_2D, up);
  glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 1, 1);
  const unsigned char mag[4] = {200, 100, 50, 255};
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, mag);
  GLenum err = glGetError();
  glDisable(GL_BLACKHOLE_RENDER_INTEL);

  glBindFramebuffer(GL_FRAMEBUFFER, f.fb);
  unsigned char c[4];
  px(32, 32, c);
  check("blackhole.dropped", ext && on && !err && c[0] == 255 && c[1] == 0 && c[2] == 0,
        "on=%d err=0x%x fb=%d,%d,%d (want 255,0,0)", on, err, c[0], c[1], c[2]);
  unsigned *m = (unsigned *)glMapBufferRange(GL_SHADER_STORAGE_BUFFER, 0, 4, GL_MAP_READ_BIT);
  unsigned v = m ? *m : 0;
  glUnmapBuffer(GL_SHADER_STORAGE_BUFFER);
  check("blackhole.compute_dropped", ext && v == 7, "ssbo=%u (want 7)", v);
  GLuint rf;
  glGenFramebuffers(1, &rf);
  glBindFramebuffer(GL_FRAMEBUFFER, rf);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, up, 0);
  unsigned char u[4];
  px(0, 0, u);
  check("blackhole.upload_kept", u[0] == 200 && u[1] == 100 && u[2] == 50, "got %d,%d,%d", u[0], u[1], u[2]);
  glBindFramebuffer(GL_FRAMEBUFFER, f.fb);
  glUseProgram(p);
  quad();
  px(32, 32, c);
  check("blackhole.after_disable", c[1] == 255 && c[0] == 0, "fb=%d,%d,%d", c[0], c[1], c[2]);
  glDeleteFramebuffers(1, &rf);
  glDeleteTextures(1, &up);
  glDeleteBuffers(1, &ssbo);
  glDeleteProgram(cp);
  glDeleteProgram(p);
}

// EXT_multiview_timer_query: a TIME_ELAPSED query around a 2-view multiview draw.
static void t_multiview_timer()
{
  bool ext = has_ext("GL_EXT_multiview_timer_query");
  auto fbtmv = (void (*)(GLenum, GLenum, GLuint, GLint, GLint, GLsizei))eglGetProcAddress("glFramebufferTextureMultiviewOVR");
  if (!fbtmv) { check("multiview_timer", false, "no glFramebufferTextureMultiviewOVR"); return; }
  GLuint t, fb, q;
  glGenTextures(1, &t);
  glBindTexture(GL_TEXTURE_2D_ARRAY, t);
  glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA8, 64, 64, 2);
  glGenFramebuffers(1, &fb);
  glBindFramebuffer(GL_FRAMEBUFFER, fb);
  fbtmv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, t, 0, 0, 2);
  std::string log;
  GLuint p = program("#version 300 es\n#extension GL_OVR_multiview : require\nlayout(num_views=2) in;\nin vec2 pos; void main(){ gl_Position = vec4(pos,0.0,1.0); }",
                     "#version 300 es\n#extension GL_OVR_multiview : require\nprecision mediump float; out vec4 o; void main(){ o = vec4(float(gl_ViewID_OVR), 1.0, 0.0, 1.0); }",
                     &log);
  if (!p) { check("multiview_timer", false, "%.120s", log.c_str()); return; }
  glViewport(0, 0, 64, 64);
  glUseProgram(p);
  auto begin = (void (*)(GLenum, GLuint))eglGetProcAddress("glBeginQueryEXT");
  auto end = (void (*)(GLenum))eglGetProcAddress("glEndQueryEXT");
  auto get = (void (*)(GLuint, GLenum, GLuint64 *))eglGetProcAddress("glGetQueryObjectui64vEXT");
  if (!begin || !end || !get) { check("multiview_timer", false, "no EXT_disjoint_timer_query"); return; }
  glGenQueries(1, &q);
  while (glGetError()) {}
  begin(GL_TIME_ELAPSED_EXT, q);
  quad();
  end(GL_TIME_ELAPSED_EXT);
  GLenum err = glGetError();
  GLuint64 ns = 0;
  get(q, GL_QUERY_RESULT, &ns);
  GLuint rf;
  glGenFramebuffers(1, &rf);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, rf);
  glFramebufferTextureLayer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, t, 0, 1);
  unsigned char c[4];
  glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, c);
  check("multiview_timer", ext && !err && ns > 0 && c[0] == 255 && c[1] == 255,
        "ext=%d err=0x%x ns=%llu view1=%d,%d", ext, err, (unsigned long long)ns, c[0], c[1]);
  glDeleteFramebuffers(1, &rf);
  glDeleteFramebuffers(1, &fb);
  glDeleteTextures(1, &t);
  glDeleteQueries(1, &q);
  glDeleteProgram(p);
}

int main(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  setvbuf(stdout, nullptr, _IOLBF, 0);
  EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  EGLint ma, mi;
  if (!eglInitialize(d, &ma, &mi)) { printf("ESREG no display\n"); return 1; }
  const char *de = eglQueryString(d, EGL_EXTENSIONS);
  bool prio = de && strstr(de, "EGL_IMG_context_priority");
  eglBindAPI(EGL_OPENGL_ES_API);
  const EGLint attrs[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2,
                          EGL_CONTEXT_PRIORITY_LEVEL_IMG, EGL_CONTEXT_PRIORITY_HIGH_IMG, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attrs);
  EGLint level = 0;
  if (c) eglQueryContext(d, c, EGL_CONTEXT_PRIORITY_LEVEL_IMG, &level);
  check("img_context_priority", prio && c && level == EGL_CONTEXT_PRIORITY_MEDIUM_IMG,
        "ext=%d ctx=%d level=0x%x (asked HIGH, want MEDIUM)", prio, c != nullptr, level);
  if (!c) {
    const EGLint plain[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
    c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, plain);
  }
  if (!c || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { printf("ESREG no context\n"); return 1; }
  if (has_ext("GL_MESA_texture_const_bandwidth")) check("const_bandwidth.string", true);
  else printf("CHECK const_bandwidth SKIP not exposed (the GL lane's 0011 owns it)\n");
  t_texture_lod();
  t_nonconst_global();
  t_precision_high();
  t_stencil(GL_STENCIL_INDEX1_OES, "stencil1", "GL_OES_stencil1");
  t_stencil(GL_STENCIL_INDEX4_OES, "stencil4", "GL_OES_stencil4");
  t_blackhole();
  t_multiview_timer();
  printf("ESREG pass=%d fail=%d\n", pass_n, fail_n);
  return fail_n ? 2 : 0;
}

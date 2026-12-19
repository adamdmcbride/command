// Pi 5 standards lane: GPU check for esalias.patch.
//  NV_viewport_array: the NV entry points resolve and drive the same state as OES_viewport_array (viewport, scissor,
//    depth range, indexed scissor enable), and a geometry shader under #extension GL_NV_viewport_array routes two
//    triangles into two viewports by gl_ViewportIndex (read back per half).
//  EXT_shader_texture_samples: textureSamples() on a 4x sampler2DMS returns 4 (written to an R32I target).
//  AMD_framebuffer_multisample_advanced: the mode list is reported and a 4/4 renderbuffer is accepted; a 4 colour /
//    2 storage request outside the list is refused.
// Prints ESEXT18 pass=N fail=M skip=K.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <cstdio>
#include <cstring>
#include <vector>
static int np, nf, ns;
static void res(const char *n, bool ok, const char *d) { printf("%s %s %s\n", ok ? "PASS" : "FAIL", n, d); ok ? np++ : nf++; }
static void skip(const char *n) { printf("SKIP %s\n", n); ns++; }
static bool has(const char *e) {
  GLint n = 0; glGetIntegerv(GL_NUM_EXTENSIONS, &n);
  for (GLint i = 0; i < n; i++) if (!strcmp((const char *)glGetStringi(GL_EXTENSIONS, i), e)) return true;
  return false;
}
static GLuint prog(const char *vs, const char *gs, const char *fs, char *log, int len) {
  GLuint p = glCreateProgram(); const char *src[3] = {vs, gs, fs}; GLenum st[3] = {GL_VERTEX_SHADER, GL_GEOMETRY_SHADER, GL_FRAGMENT_SHADER};
  for (int i = 0; i < 3; i++) {
    if (!src[i]) continue;
    GLuint s = glCreateShader(st[i]); glShaderSource(s, 1, &src[i], nullptr); glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { glGetShaderInfoLog(s, len, nullptr, log); return 0; }
    glAttachShader(p, s);
  }
  glLinkProgram(p); GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) { glGetProgramInfoLog(p, len, nullptr, log); return 0; }
  return p;
}
typedef void (*PFNVAV)(GLuint, GLsizei, const GLfloat *);
typedef void (*PFNSI)(GLuint, GLint, GLint, GLsizei, GLsizei);
typedef void (*PFNDRI)(GLuint, GLfloat, GLfloat);
typedef void (*PFNGF)(GLenum, GLuint, GLfloat *);
typedef void (*PFNEI)(GLenum, GLuint);
typedef GLboolean (*PFNIEI)(GLenum, GLuint);
typedef void (*PFNRSMA)(GLenum, GLsizei, GLsizei, GLenum, GLsizei, GLsizei);
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, (void *)EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(dpy, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  char d[600], log[400] = "";

  if (!has("GL_NV_viewport_array")) skip("nv_viewport_array");
  else {
    auto vav = (PFNVAV)eglGetProcAddress("glViewportArrayvNV");
    auto si = (PFNSI)eglGetProcAddress("glScissorIndexedNV");
    auto dri = (PFNDRI)eglGetProcAddress("glDepthRangeIndexedfNV");
    auto gf = (PFNGF)eglGetProcAddress("glGetFloati_vNV");
    auto en = (PFNEI)eglGetProcAddress("glEnableiNV");
    auto ie = (PFNIEI)eglGetProcAddress("glIsEnablediNV");
    auto dis = (PFNEI)eglGetProcAddress("glDisableiNV");
    bool all = vav && si && dri && gf && en && ie && dis;
    snprintf(d, sizeof d, "entry points %s", all ? "all resolve" : "missing");
    res("nv_viewport_array_entry_points", all, d);
    if (all) {
      glGetError();
      const float vp[8] = {0, 0, 32, 64, 32, 0, 32, 64}; vav(0, 2, vp);
      si(1, 3, 4, 5, 6); dri(1, 0.25f, 0.75f); en(GL_SCISSOR_TEST, 1);
      float v1[4], dr[2]; gf(GL_VIEWPORT, 1, v1); gf(GL_DEPTH_RANGE, 1, dr);
      GLint sc[4]; glGetIntegeri_v(GL_SCISSOR_BOX, 1, sc);
      bool e1 = ie(GL_SCISSOR_TEST, 1), e0 = ie(GL_SCISSOR_TEST, 0); dis(GL_SCISSOR_TEST, 1);
      GLint maxv = 0; glGetIntegerv(0x825B /* MAX_VIEWPORTS_NV */, &maxv);
      GLenum err = glGetError();
      bool ok = v1[0] == 32 && v1[2] == 32 && v1[3] == 64 && dr[0] == 0.25f && dr[1] == 0.75f && sc[0] == 3 && sc[3] == 6 &&
                e1 && !e0 && maxv >= 16 && !err;
      snprintf(d, sizeof d, "vp1=%g,%g,%g,%g dr1=%g,%g sc1=%d,%d,%d,%d en1=%d en0=%d max=%d err=0x%x", v1[0], v1[1], v1[2], v1[3],
               dr[0], dr[1], sc[0], sc[1], sc[2], sc[3], e1, e0, maxv, err);
      res("nv_viewport_array_state", ok, d);
      /* GS routes primitive i to viewport i; each covers its whole viewport. */
      const char *vs = "#version 310 es\nvoid main() { gl_Position = vec4(0.0); }\n";
      const char *gs = "#version 310 es\n#extension GL_NV_viewport_array : require\nlayout(points) in;\n"
                       "layout(triangle_strip, max_vertices = 8) out;\nflat out int vi;\n"
                       "void main() { for (int i = 0; i < 2; i++) { const vec2 c[4] = vec2[4](vec2(-1,-1), vec2(1,-1), vec2(-1,1), vec2(1,1));\n"
                       "  for (int k = 0; k < 4; k++) { gl_Position = vec4(c[k], 0.0, 1.0); gl_ViewportIndex = i; vi = i; EmitVertex(); }\n"
                       "  EndPrimitive(); } if (gl_MaxViewports < 2) gl_Position = vec4(2.0); }\n";
      const char *fs = "#version 310 es\nprecision mediump float;\nflat in int vi;\nout vec4 o;\n"
                       "void main() { o = vi == 0 ? vec4(1, 0, 0, 1) : vec4(0, 1, 0, 1); }\n";
      GLuint p = prog(vs, gs, fs, log, sizeof log);
      if (!p) res("nv_viewport_array_gs", false, log);
      else {
        GLuint tex, fbo, vao; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 64, 64);
        glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        glGenVertexArrays(1, &vao); glBindVertexArray(vao);
        glClearColor(0, 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT); glUseProgram(p); glDrawArrays(GL_POINTS, 0, 1);
        std::vector<unsigned char> px(64 * 64 * 4); glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        int bad = 0;
        for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) {
          const unsigned char *q = &px[(y * 64 + x) * 4];
          bad += x < 32 ? !(q[0] == 255 && q[1] == 0) : !(q[0] == 0 && q[1] == 255);
        }
        snprintf(d, sizeof d, "wrong_pixels=%d/4096 err=0x%x", bad, glGetError());
        res("nv_viewport_array_gs", bad == 0, d);
      }
    }
  }

  if (!has("GL_EXT_shader_texture_samples")) skip("ext_shader_texture_samples");
  else {
    const char *vs = "#version 310 es\nvoid main() { vec2 c[3] = vec2[3](vec2(-1,-1), vec2(3,-1), vec2(-1,3)); gl_Position = vec4(c[gl_VertexID], 0, 1); }\n";
    const char *fs = "#version 310 es\n#extension GL_EXT_shader_texture_samples : require\nprecision highp int;\n"
                     "uniform highp sampler2DMS s;\nout highp ivec4 o;\nvoid main() { o = ivec4(textureSamples(s)); }\n";
    GLuint p = prog(vs, nullptr, fs, log, sizeof log);
    if (!p) res("ext_shader_texture_samples", false, log);
    else {
      GLuint ms, rt, fbo, vao; glGenTextures(1, &ms); glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, ms);
      glTexStorage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, 4, GL_RGBA8, 8, 8, GL_TRUE);
      glGenTextures(1, &rt); glBindTexture(GL_TEXTURE_2D, rt); glTexStorage2D(GL_TEXTURE_2D, 1, GL_R32I, 8, 8);
      glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt, 0);
      glViewport(0, 0, 8, 8); glGenVertexArrays(1, &vao); glBindVertexArray(vao);
      glUseProgram(p); glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, ms);
      glUniform1i(glGetUniformLocation(p, "s"), 0); glDrawArrays(GL_TRIANGLES, 0, 3);
      GLint v[4] = {0}; glReadPixels(0, 0, 1, 1, GL_RGBA_INTEGER, GL_INT, v);
      snprintf(d, sizeof d, "textureSamples=%d (want 4) err=0x%x", v[0], glGetError());
      res("ext_shader_texture_samples", v[0] == 4, d);
    }
  }

  if (!has("GL_AMD_framebuffer_multisample_advanced")) skip("amd_framebuffer_multisample_advanced");
  else {
    GLint n = 0; glGetIntegerv(0x91B6 /* NUM_SUPPORTED_MULTISAMPLE_MODES_AMD */, &n);
    std::vector<GLint> modes(3 * (n > 0 ? n : 1)); glGetIntegerv(0x91B7 /* SUPPORTED_MULTISAMPLE_MODES_AMD */, modes.data());
    auto rs = (PFNRSMA)eglGetProcAddress("glRenderbufferStorageMultisampleAdvancedAMD");
    GLuint rb; glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb); glGetError();
    GLenum e44 = GL_INVALID_OPERATION, e42 = GL_NO_ERROR;
    if (rs) { rs(GL_RENDERBUFFER, 4, 4, GL_RGBA8, 16, 16); e44 = glGetError(); rs(GL_RENDERBUFFER, 4, 2, GL_RGBA8, 16, 16); e42 = glGetError(); }
    snprintf(d, sizeof d, "modes=%d first=%d/%d/%d 4/4 err=0x%x 4/2 err=0x%x (want refused)", n, modes[0], modes[1], modes[2], e44, e42);
    res("amd_framebuffer_multisample_advanced", rs && n >= 1 && !e44 && e42 != GL_NO_ERROR, d);
  }
  printf("ESEXT18 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}

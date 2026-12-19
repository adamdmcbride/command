// SPDX-License-Identifier: MIT
// Pi 5 hw lane: audit row 34. Can the 7.1.10 "GL Shader State Record Draw Index" hand the
// vertex shader its base vertex and draw index (bits vs_basevertex / vs_drawindex), so the
// driver no longer maps the indirect buffer on the CPU (base vertex) or splits multi-draws
// (draw ID)? Kit h23p: V3D_PROBE_BV=<order> sets the record bits and reads the extra words
// from the VPM in the given order (i instance, b base instance, v vertex, B base vertex,
// D draw index). Without V3D_PROBE_BV the stock CPU paths give the reference.
// The VS captures (gl_VertexID, gl_BaseVertexARB, gl_DrawIDARB, gl_InstanceID) per point for:
//   direct    glDrawElementsBaseVertex, indices 0..3, base vertex 7
//   negative  indices 4..7, base vertex -2
//   indirect  one DrawElementsIndirect record, base vertex 11
//   multi     glMultiDrawElementsIndirect, 3 records, base vertex 0, 20, 40
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
typedef void (*PFNMDEI)(GLenum, GLenum, const void *, GLsizei, GLsizei);
typedef void (*PFNDEBV)(GLenum, GLsizei, GLenum, const void *, GLint);
static GLuint sh(GLenum t, const char *src) {
  GLuint s = glCreateShader(t); glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char m[2048]{}; glGetShaderInfoLog(s, sizeof m, nullptr, m); fprintf(stderr, "COMPILE %s\n", m); exit(3); }
  return s;
}
int main() {
  auto d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  CHECK(d && eglInitialize(d, nullptr, nullptr)); CHECK(eglBindAPI(EGL_OPENGL_API));
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 0, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
  auto c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  CHECK(c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c));
  auto mdei = (PFNMDEI)eglGetProcAddress("glMultiDrawElementsIndirect");
  auto debv = (PFNDEBV)eglGetProcAddress("glDrawElementsBaseVertex");
  CHECK(mdei && debv);
  const char *vs = "#version 400 core\n#extension GL_ARB_shader_draw_parameters : require\n"
                   "out ivec4 r;void main(){r=ivec4(gl_VertexID,gl_BaseVertexARB,gl_DrawIDARB,gl_InstanceID);gl_Position=vec4(0,0,0,1);}\n";
  GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, vs));
  const char *vv[] = {"r"}; glTransformFeedbackVaryings(p, 1, vv, GL_INTERLEAVED_ATTRIBS); glLinkProgram(p);
  GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok); CHECK(ok); glUseProgram(p);
  GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
  // Surfaceless: draws need a complete framebuffer even with rasterizer discard.
  {GLuint fb, rb; glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 4, 4); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);}
  GLuint ib; glGenBuffers(1, &ib); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib);
  const GLuint idx[8] = {0, 1, 2, 3, 4, 5, 6, 7}; glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof idx, idx, GL_STATIC_DRAW);
  struct Cmd { GLuint count, inst, first; GLint bv; GLuint binst; };
  const Cmd cmds[4] = {{4, 1, 0, 11, 0}, {4, 1, 0, 0, 0}, {4, 1, 0, 20, 0}, {4, 1, 0, 40, 0}};
  GLuint db; glGenBuffers(1, &db); glBindBuffer(GL_DRAW_INDIRECT_BUFFER, db); glBufferData(GL_DRAW_INDIRECT_BUFFER, sizeof cmds, cmds, GL_STATIC_DRAW);
  const int total = 4 + 4 + 4 + 12;
  GLuint tf; glGenBuffers(1, &tf); glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, tf);
  std::vector<GLint> init(total * 4, -99); glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, init.size() * 4, init.data(), GL_STATIC_READ);
  glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, tf);
  glEnable(GL_RASTERIZER_DISCARD);
  glBeginTransformFeedback(GL_POINTS);
  debv(GL_POINTS, 4, GL_UNSIGNED_INT, (void *)0, 7);
  debv(GL_POINTS, 4, GL_UNSIGNED_INT, (void *)16, -2);
  glDrawElementsIndirect(GL_POINTS, GL_UNSIGNED_INT, (void *)0);
  mdei(GL_POINTS, GL_UNSIGNED_INT, (void *)sizeof(Cmd), 3, sizeof(Cmd));
  glEndTransformFeedback();
  GLint *m = (GLint *)glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, init.size() * 4, GL_MAP_READ_BIT); CHECK(m);
  // want: vid = index + bv, bv, drawid, instance 0
  struct W { int idx0, bv, draw; } want[6] = {{0, 7, 0}, {4, -2, 0}, {0, 11, 0}, {0, 0, 0}, {0, 20, 1}, {0, 40, 2}};
  int bad = 0;
  for (int g = 0; g < 6; g++) for (int k = 0; k < 4; k++) {
    GLint *r = &m[(g * 4 + k) * 4];
    bool good = r[0] == want[g].idx0 + k + want[g].bv && r[1] == want[g].bv && r[2] == want[g].draw && r[3] == 0;
    if (!good) bad++;
    if (k == 0 || !good)
      printf("BVPROBE draw %d vertex %d got vid=%d bv=%d draw=%d inst=%d want %d %d %d 0 %s\n", g, k, r[0], r[1], r[2], r[3],
             want[g].idx0 + k + want[g].bv, want[g].bv, want[g].draw, good ? "ok" : "BAD");
  }
  printf("BVPROBE order=%s bad=%d gl=%x %s\n", getenv("V3D_PROBE_BV") ? getenv("V3D_PROBE_BV") : "(stock)", bad, glGetError(), bad ? "FAIL" : "PASS");
  return 0;
}

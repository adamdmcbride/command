// SPDX-License-Identifier: MIT
// Pi 5 hw lane: audit row 47, ARB_shader_group_vote in VS, TCS and TES on the QPU.
// With V3D_PROBE_NATIVE_VOTE=1 (kit h23p) the driver keeps the QPU vote instructions instead of
// lowering each invocation to its own group. The question is whether lanes that carry no
// invocation (the tail of a partial 16-vertex batch, unused TCS lanes) leak into the vote.
// Every check below must hold for any grouping of real invocations:
//   all(id < count) == true, any(id >= count) == false, allEqual(id < count) == true,
//   any(id == 0) is true for invocation 0, all(id != 0) is false for invocation 0.
// Captured by transform feedback; one failure count per stage.
// Usage: voteprobe [count=17]   (count vertices; count patches of 3 for the TCS/TES part)
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint sh(GLenum t, const std::string &src) {
  GLuint s = glCreateShader(t); const char *p = src.c_str(); glShaderSource(s, 1, &p, nullptr); glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char m[2048]{}; glGetShaderInfoLog(s, sizeof m, nullptr, m); fprintf(stderr, "COMPILE %s\n%s\n", m, p); exit(3); }
  return s;
}
static const char *V = "#version 400 core\n#extension GL_ARB_shader_group_vote : require\n";
static std::string checks(const std::string &id, const std::string &n) {
  return "uint f=0u;\n"
         "if(!allInvocationsARB(" + id + "<" + n + "))f|=1u;\n"
         "if(anyInvocationARB(" + id + ">=" + n + "))f|=2u;\n"
         "if(!allInvocationsEqualARB(" + id + "<" + n + "))f|=4u;\n"
         "bool a0=anyInvocationARB(" + id + "==0);if(" + id + "==0&&!a0)f|=8u;\n"
         "bool n0=allInvocationsARB(" + id + "!=0);if(" + id + "==0&&n0)f|=16u;\n";
}
static int run(const std::string &vs, const std::string &tcs, const std::string &tes, int verts, int prims, GLenum xfbmode, int nout, const char *name,
               const std::string &gs = "", int pre = 0) {
  GLuint p = glCreateProgram();
  glAttachShader(p, sh(GL_VERTEX_SHADER, vs));
  if (!gs.empty()) glAttachShader(p, sh(GL_GEOMETRY_SHADER, gs));
  if (!tcs.empty()) { glAttachShader(p, sh(GL_TESS_CONTROL_SHADER, tcs)); glAttachShader(p, sh(GL_TESS_EVALUATION_SHADER, tes)); }
  const char *vv[] = {"r_f"}; glTransformFeedbackVaryings(p, 1, vv, GL_INTERLEAVED_ATTRIBS); glLinkProgram(p);
  GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) { char m[2048]{}; glGetProgramInfoLog(p, sizeof m, nullptr, m); fprintf(stderr, "LINK %s\n", m); exit(4); }
  GLuint buf; glGenBuffers(1, &buf); glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, buf);
  std::vector<GLuint> init(nout, 0xdeadu); glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, nout * 4, init.data(), GL_STATIC_READ);
  glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, buf); glUseProgram(p);
  glEnable(GL_RASTERIZER_DISCARD);
  // pre > 0: first a 64-vertex draw with attribute a = 7777 (outside transform feedback), so that
  // stale VPM contents from it would show up in idle lanes of the measured draw (a = 0 there).
  if (pre) { glUniform1i(glGetUniformLocation(p, "base"), 0); glDrawArrays(GL_POINTS, 0, pre); glUniform1i(glGetUniformLocation(p, "base"), pre); }
  glBeginTransformFeedback(xfbmode);
  if (!tcs.empty()) { glPatchParameteri(GL_PATCH_VERTICES, 3); glDrawArrays(GL_PATCHES, 0, verts); } else glDrawArrays(GL_POINTS, pre, verts);
  glEndTransformFeedback();
  GLuint *m = (GLuint *)glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, nout * 4, GL_MAP_READ_BIT); CHECK(m);
  int bad = 0, unwritten = 0; unsigned bits = 0;
  for (int i = 0; i < nout; i++) { if (m[i] == 0xdeadu) unwritten++; else if (m[i]) { bad++; bits |= m[i]; } }
  glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);
  printf("VOTEPROBE %s count=%d outputs=%d bad=%d bits=0x%x unwritten=%d gl=%x %s\n", name, prims, nout, bad, bits, unwritten, glGetError(),
         bad || unwritten ? "FAIL" : "PASS");
  return bad;
}
int main(int argc, char **argv) {
  int n = argc > 1 ? atoi(argv[1]) : 17;
  auto d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  CHECK(d && eglInitialize(d, nullptr, nullptr)); CHECK(eglBindAPI(EGL_OPENGL_API));
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 0, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
  auto c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  CHECK(c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c));
  GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
  {GLuint fb, rb; glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 4, 4); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);}
  std::string N = std::to_string(n);
  // VS: n points.
  std::string vs = std::string(V) + "flat out uint r_f;\nvoid main(){int id=gl_VertexID;\n" + checks("id", N) + "r_f=f;gl_Position=vec4(0,0,0,1);}\n";
  run(vs, "", "", n, n, GL_POINTS, n, "vs");
  // VS with a vertex attribute: 64 vertices of a = 7777 drawn first, then n vertices of a = 0.
  {
    std::vector<float> av(64 + n, 0.0f); for (int i = 0; i < 64; i++) av[i] = 7777.0f;
    GLuint vb; glGenBuffers(1, &vb); glBindBuffer(GL_ARRAY_BUFFER, vb); glBufferData(GL_ARRAY_BUFFER, av.size() * 4, av.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 1, GL_FLOAT, GL_FALSE, 0, nullptr); glEnableVertexAttribArray(0);
    std::string vsa = std::string(V) + "layout(location=0) in float a;uniform int base;flat out uint r_f;\nvoid main(){uint f=0u;\n"
                      "if(anyInvocationARB(a==7777.0)&&base>0)f|=1u;\nif(!allInvocationsARB(a==0.0)&&base>0)f|=2u;\n"
                      "if(!allInvocationsEqualARB(a==0.0)&&base>0)f|=4u;\nr_f=f;gl_Position=vec4(0,0,0,1);}\n";
    run(vsa, "", "", n, n, GL_POINTS, n, "vs-stale-attr", "", 64);
    glDisableVertexAttribArray(0);
  }
  // KHR_shader_subgroup ballot in the VS: each vertex records how many lanes its subgroup ballot
  // counts. Valid results partition the n real vertices: v vertices report v. Idle lanes counted
  // as active show up as a value no partition of n allows (for n = 1, anything but 1).
  {
    GLint st = 0, ft = 0, sz = 0;
    glGetIntegerv(0x9533 /*GL_SUBGROUP_SUPPORTED_STAGES_KHR*/, &st); glGetIntegerv(0x9534 /*GL_SUBGROUP_SUPPORTED_FEATURES_KHR*/, &ft);
    glGetIntegerv(0x9532 /*GL_SUBGROUP_SIZE_KHR*/, &sz); glGetError();
    printf("VOTEPROBE subgroup size=%d stages=0x%x features=0x%x\n", sz, st, ft);
    if ((st & 1) && (ft & 8 /*BALLOT*/)) {
      std::string vb = "#version 400 core\n#extension GL_KHR_shader_subgroup_ballot : require\nflat out uint r_f;\n"
                       "void main(){r_f=subgroupBallotBitCount(subgroupBallot(true));gl_Position=vec4(0,0,0,1);}\n";
      GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, vb));
      const char *vv[] = {"r_f"}; glTransformFeedbackVaryings(p, 1, vv, GL_INTERLEAVED_ATTRIBS); glLinkProgram(p);
      GLuint buf; glGenBuffers(1, &buf); glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, buf);
      std::vector<GLuint> init(n, 0xdeadu); glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, n * 4, init.data(), GL_STATIC_READ);
      glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, buf); glUseProgram(p); glEnable(GL_RASTERIZER_DISCARD);
      glBeginTransformFeedback(GL_POINTS); glDrawArrays(GL_POINTS, 0, n); glEndTransformFeedback();
      GLuint *m = (GLuint *)glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, n * 4, GL_MAP_READ_BIT); CHECK(m);
      std::vector<int> hist(65, 0); int other = 0;
      for (int i = 0; i < n; i++) { if (m[i] >= 1 && m[i] <= 64) hist[m[i]]++; else other++; }
      bool ok = other == 0; std::string h;
      for (int v = 1; v <= 64; v++) if (hist[v]) { h += " " + std::to_string(v) + "x" + std::to_string(hist[v]); if (hist[v] % v) ok = false; }
      glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);
      printf("VOTEPROBE vs-ballot count=%d hist=%s other=%d %s\n", n, h.c_str(), other, ok ? "PASS" : "FAIL");
    }
  }
  // GS: one invocation per input point, n points; id = gl_PrimitiveIDIn.
  std::string vsg = std::string(V) + "void main(){gl_Position=vec4(0,0,0,1);}\n";
  std::string gs = std::string(V) + "layout(points) in;layout(points,max_vertices=1) out;flat out uint r_f;\nvoid main(){int id=gl_PrimitiveIDIn;\n" +
                   checks("id", N) + "r_f=f;gl_Position=vec4(0,0,0,1);EmitVertex();}\n";
  run(vsg, "", "", n, n, GL_POINTS, n, "gs", gs);
  // TCS with 3 output vertices per patch (13 idle lanes), n patches; TES passes the TCS flags on.
  std::string vs2 = std::string(V) + "void main(){gl_Position=vec4(0,0,0,1);}\n";
  std::string tcs = std::string(V) + "layout(vertices=3) out;\nflat out uint t_f[];\nvoid main(){int id=gl_InvocationID;\n" + checks("id", "3") +
                    "t_f[gl_InvocationID]=f;gl_out[gl_InvocationID].gl_Position=vec4(0,0,0,1);\n"
                    "gl_TessLevelOuter[0]=1.0;gl_TessLevelOuter[1]=1.0;gl_TessLevelOuter[2]=1.0;gl_TessLevelInner[0]=1.0;}\n";
  std::string tes_t = std::string(V) + "layout(triangles,point_mode) in;\nflat in uint t_f[];\nflat out uint r_f;\nvoid main(){r_f=t_f[0]|t_f[1]|t_f[2];gl_Position=vec4(0,0,0,1);}\n";
  run(vs2, tcs, tes_t, 3 * n, n, GL_POINTS, 3 * n, "tcs");
  // TES: n patches x 3 points; the vote runs over TES invocations, id = primitive*3 + corner.
  std::string tcs2 = std::string(V) + "layout(vertices=3) out;\nvoid main(){gl_out[gl_InvocationID].gl_Position=vec4(0,0,0,1);"
                     "gl_TessLevelOuter[0]=1.0;gl_TessLevelOuter[1]=1.0;gl_TessLevelOuter[2]=1.0;gl_TessLevelInner[0]=1.0;}\n";
  std::string tes = std::string(V) + "layout(triangles,point_mode) in;\nflat out uint r_f;\nvoid main(){int id=gl_PrimitiveID*3+int(round(gl_TessCoord.y*1.0+gl_TessCoord.z*2.0));\n" +
                    checks("id", std::to_string(3 * n)) + "r_f=f;gl_Position=vec4(0,0,0,1);}\n";
  run(vs2, tcs2, tes, 3 * n, n, GL_POINTS, 3 * n, "tes");
  return 0;
}

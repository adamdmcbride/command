// SPDX-License-Identifier: MIT
// Pi 5 hw lane: audit row 36, pipeline statistics from V3D performance counters.
// Uses GL_AMD_performance_monitor (Mesa maps it onto the kernel perfmon, DRM_IOCTL_V3D_PERFMON_*)
// and draws four batches of 64 triangles, one batch per monitor:
//   inside   wholly inside the viewport                  want: binned 64, clipped 0, outside 0, reversed 0
//   outside  wholly right of the viewport (x > 1)        want: discarded outside 64
//   crossing straddle the right edge (need clipping)     want: need-clipping 64, binned 64
//   back     inside but clockwise, GL_CULL_FACE on       want: discarded reversed 64
// Prints every counter whose name holds PTB, CLIP, PRIM or VERT for each batch, after
// subtracting an empty-draw baseline.
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint sh(GLenum t, const char *src) {
  GLuint s = glCreateShader(t); glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); CHECK(ok); return s;
}
#define P(name) auto name = (PFN##name##PROC)eglGetProcAddress(#name)
typedef void (GL_APIENTRYP PFNglGetPerfMonitorGroupsAMDPROC)(GLint *, GLsizei, GLuint *);
typedef void (GL_APIENTRYP PFNglGetPerfMonitorCountersAMDPROC)(GLuint, GLint *, GLint *, GLsizei, GLuint *);
typedef void (GL_APIENTRYP PFNglGetPerfMonitorCounterStringAMDPROC)(GLuint, GLuint, GLsizei, GLsizei *, GLchar *);
typedef void (GL_APIENTRYP PFNglGetPerfMonitorCounterInfoAMDPROC)(GLuint, GLuint, GLenum, void *);
typedef void (GL_APIENTRYP PFNglGenPerfMonitorsAMDPROC)(GLsizei, GLuint *);
typedef void (GL_APIENTRYP PFNglSelectPerfMonitorCountersAMDPROC)(GLuint, GLboolean, GLuint, GLint, GLuint *);
typedef void (GL_APIENTRYP PFNglBeginPerfMonitorAMDPROC)(GLuint);
typedef void (GL_APIENTRYP PFNglEndPerfMonitorAMDPROC)(GLuint);
typedef void (GL_APIENTRYP PFNglGetPerfMonitorCounterDataAMDPROC)(GLuint, GLenum, GLsizei, GLuint *, GLint *);
int main() {
  auto d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  CHECK(d && eglInitialize(d, nullptr, nullptr)); CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE};
  auto c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  CHECK(c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c));
  const char *ext = (const char *)glGetString(GL_EXTENSIONS);
  printf("PERFPROBE AMD_performance_monitor=%d\n", strstr(ext, "GL_AMD_performance_monitor") != nullptr);
  P(glGetPerfMonitorGroupsAMD); P(glGetPerfMonitorCountersAMD); P(glGetPerfMonitorCounterStringAMD);
  P(glGenPerfMonitorsAMD); P(glSelectPerfMonitorCountersAMD); P(glBeginPerfMonitorAMD); P(glEndPerfMonitorAMD);
  P(glGetPerfMonitorCounterDataAMD);
  CHECK(glGetPerfMonitorGroupsAMD && glGenPerfMonitorsAMD);
  GLint ng = 0; glGetPerfMonitorGroupsAMD(&ng, 0, nullptr);
  std::vector<GLuint> groups(ng); glGetPerfMonitorGroupsAMD(nullptr, ng, groups.data());
  struct Ctr { GLuint g, id; std::string name; };
  std::vector<Ctr> sel;
  for (GLuint g : groups) {
    GLint n = 0, maxa = 0; glGetPerfMonitorCountersAMD(g, &n, &maxa, 0, nullptr);
    std::vector<GLuint> ids(n); glGetPerfMonitorCountersAMD(g, nullptr, nullptr, n, ids.data());
    for (GLuint id : ids) {
      char nm[128]{}; glGetPerfMonitorCounterStringAMD(g, id, sizeof nm, nullptr, nm);
      std::string s(nm);
      if (s.find("PTB") != std::string::npos || s.find("CLIP") != std::string::npos ||
          s.find("rim") != std::string::npos || s.find("PRIM") != std::string::npos) sel.push_back({g, id, s});
    }
    printf("PERFPROBE group %u: %d counters, max active %d\n", g, n, maxa);
  }
  printf("PERFPROBE selected %zu counters\n", sel.size());
  const char *vs = "#version 310 es\nlayout(location=0) in vec2 p;void main(){gl_Position=vec4(p,0,1);}\n";
  const char *fs = "#version 310 es\nprecision mediump float;out vec4 o;void main(){o=vec4(1);}\n";
  GLuint prog = glCreateProgram(); glAttachShader(prog, sh(GL_VERTEX_SHADER, vs)); glAttachShader(prog, sh(GL_FRAGMENT_SHADER, fs));
  glLinkProgram(prog); glUseProgram(prog);
  GLuint rb, fb; glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 64, 64);
  glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE); glViewport(0, 0, 64, 64);
  auto tris = [](float x0, float x1, bool cw) {
    std::vector<float> v;
    for (int i = 0; i < 64; i++) {
      float y = -0.9f + i * 0.028f;
      float A[2] = {x0, y}, B[2] = {x1, y}, C[2] = {x0, y + 0.02f};
      if (cw) std::swap(B, C);
      v.insert(v.end(), {A[0], A[1], B[0], B[1], C[0], C[1]});
    }
    return v;
  };
  struct Batch { const char *name; std::vector<float> v; bool cull; } batches[] = {
    {"empty", {}, false}, {"inside", tris(-0.5f, 0.5f, false), false}, {"outside", tris(1.5f, 2.5f, false), false},
    {"crossing", tris(0.5f, 1.5f, false), false}, {"back", tris(-0.5f, 0.5f, true), true},
  };
  GLuint vao, vb; glGenVertexArrays(1, &vao); glBindVertexArray(vao); glGenBuffers(1, &vb);
  glBindBuffer(GL_ARRAY_BUFFER, vb); glEnableVertexAttribArray(0);
  std::vector<std::vector<uint64_t>> res;
  for (auto &b : batches) {
    std::vector<uint64_t> vals(sel.size(), 0);
    // Counters may exceed the active limit: one monitor per counter, one draw each.
    for (size_t k = 0; k < sel.size(); k++) {
      GLuint mon; glGenPerfMonitorsAMD(1, &mon);
      GLuint id = sel[k].id; glSelectPerfMonitorCountersAMD(mon, GL_TRUE, sel[k].g, 1, &id);
      if (b.cull) { glEnable(GL_CULL_FACE); glCullFace(GL_BACK); glFrontFace(GL_CCW); } else glDisable(GL_CULL_FACE);
      glBufferData(GL_ARRAY_BUFFER, b.v.size() * 4 + 4, b.v.empty() ? nullptr : b.v.data(), GL_STATIC_DRAW);
      glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
      glBeginPerfMonitorAMD(mon); glClear(GL_COLOR_BUFFER_BIT);
      glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(b.v.size() / 2));
      glEndPerfMonitorAMD(mon);
      GLuint avail = 0; for (int t = 0; t < 1000 && !avail; t++) glGetPerfMonitorCounterDataAMD(mon, GL_PERFMON_RESULT_AVAILABLE_AMD, 4, &avail, nullptr);
      GLuint buf[16]{}; GLint w = 0; glGetPerfMonitorCounterDataAMD(mon, GL_PERFMON_RESULT_AMD, sizeof buf, buf, &w);
      // Each record: group, counter, value (uint64 for v3d's counters).
      if (w >= 16) vals[k] = (uint64_t)buf[2] | (uint64_t)buf[3] << 32; else if (w >= 12) vals[k] = buf[2];
    }
    res.push_back(vals);
  }
  for (size_t k = 0; k < sel.size(); k++) {
    printf("PERFPROBE %-48s", sel[k].name.c_str());
    for (size_t bi = 1; bi < res.size(); bi++) printf(" %s=%lld", batches[bi].name, (long long)(res[bi][k] - res[0][k]));
    printf("  (empty=%llu)\n", (unsigned long long)res[0][k]);
  }
  printf("PERFPROBE done gl=%x\n", glGetError());
  return 0;
}

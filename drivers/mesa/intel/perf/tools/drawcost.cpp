// drawcost: CPU cost per GL draw call on Crocus, in the style of piglit's drawoverhead (Marek Olšák, MIT).
// Surfaceless EGL + GLES 3, a 64x64 FBO, tiny draws, so the GPU is idle and the time is driver CPU.
// Cases: same state; a uniform change per draw; a texture change; a vertex buffer change; a program change;
// a blend/depth state change. Prints "case ns_per_draw draws_per_s" lines, the median of 5 trials.
// usage: drawcost [draws_per_trial=20000] [only_case]
#include <epoxy/egl.h>
#include <epoxy/gl.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

static GLuint compile(GLenum t, const char *src) {
  GLuint s = glCreateShader(t);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char log[1024]; glGetShaderInfoLog(s, sizeof log, nullptr, log); fprintf(stderr, "%s\n", log); exit(2); }
  return s;
}
static GLuint program(float tint) {
  const char *vs = "#version 300 es\nlayout(location=0) in vec2 p; uniform vec2 off; void main(){gl_Position=vec4(p*0.01+off,0.0,1.0);}";
  char fs[512];
  snprintf(fs, sizeof fs, "#version 300 es\nprecision mediump float; uniform sampler2D t; uniform vec4 c; out vec4 o;"
           " void main(){o=texture(t,vec2(0.5))*c*%f;}", tint);
  GLuint p = glCreateProgram();
  glAttachShader(p, compile(GL_VERTEX_SHADER, vs));
  glAttachShader(p, compile(GL_FRAGMENT_SHADER, fs));
  glLinkProgram(p);
  return p;
}

int main(int argc, char **argv) {
  const int n = argc > 1 ? atoi(argv[1]) : 20000;
  EGLDisplay d = eglGetPlatformDisplayEXT(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  if (!eglInitialize(d, nullptr, nullptr)) { fprintf(stderr, "no EGL\n"); return 1; }
  eglBindAPI(EGL_OPENGL_ES_API);
  const EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
  if (!c || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { fprintf(stderr, "no context\n"); return 1; }
  fprintf(stderr, "%s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));

  GLuint fbo, rb;
  glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 64, 64);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
  glViewport(0, 0, 64, 64);

  const float tri[] = {0, 0, 1, 0, 0, 1};
  GLuint vbo[2], vao[2], tex[2];
  glGenBuffers(2, vbo); glGenVertexArrays(2, vao); glGenTextures(2, tex);
  for (int i = 0; i < 2; i++) {
    glBindVertexArray(vao[i]); glBindBuffer(GL_ARRAY_BUFFER, vbo[i]);
    glBufferData(GL_ARRAY_BUFFER, sizeof tri, tri, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr); glEnableVertexAttribArray(0);
    unsigned px = 0xff808080u + i;
    glBindTexture(GL_TEXTURE_2D, tex[i]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  }
  GLuint prog[2] = {program(1.0f), program(0.5f)};
  GLint off[2], col[2];
  for (int i = 0; i < 2; i++) { off[i] = glGetUniformLocation(prog[i], "off"); col[i] = glGetUniformLocation(prog[i], "c"); }
  auto reset = [&] {
    glUseProgram(prog[0]); glBindVertexArray(vao[0]); glBindTexture(GL_TEXTURE_2D, tex[0]);
    glUniform4f(col[0], 1, 1, 1, 1); glUniform2f(off[0], 0, 0); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST);
  };
  struct Case { const char *name; std::function<void(int)> f; };
  std::vector<Case> cases = {
      {"same", [&](int) { glDrawArrays(GL_TRIANGLES, 0, 3); }},
      {"uniform", [&](int i) { glUniform2f(off[0], (i & 7) * 0.01f, 0); glDrawArrays(GL_TRIANGLES, 0, 3); }},
      {"texture", [&](int i) { glBindTexture(GL_TEXTURE_2D, tex[i & 1]); glDrawArrays(GL_TRIANGLES, 0, 3); }},
      {"vbo", [&](int i) { glBindVertexArray(vao[i & 1]); glDrawArrays(GL_TRIANGLES, 0, 3); }},
      {"program", [&](int i) { glUseProgram(prog[i & 1]); glDrawArrays(GL_TRIANGLES, 0, 3); }},
      {"blend", [&](int i) { (i & 1) ? glEnable(GL_BLEND) : glDisable(GL_BLEND); glDrawArrays(GL_TRIANGLES, 0, 3); }},
      {"mixed", [&](int i) {  // a typical material switch: program, texture, vertex buffer, two uniforms
         int k = (i >> 2) & 1; glUseProgram(prog[k]); glBindTexture(GL_TEXTURE_2D, tex[k]); glBindVertexArray(vao[k]);
         glUniform2f(off[k], (i & 7) * 0.01f, 0); glUniform4f(col[k], 1, 1, 1, 1); glDrawArrays(GL_TRIANGLES, 0, 3); }},
  };
  const char *only = argc > 2 ? argv[2] : nullptr;
  for (auto &cs : cases) {
    if (only && std::string(only) != cs.name) continue;
    std::vector<double> t;
    for (int trial = 0; trial < 6; trial++) {
      reset(); glFinish();
      auto a = std::chrono::steady_clock::now();
      for (int i = 0; i < n; i++) cs.f(i);
      glFinish();
      auto b = std::chrono::steady_clock::now();
      if (trial) t.push_back(std::chrono::duration<double, std::nano>(b - a).count() / n);  // trial 0 warms up
    }
    std::sort(t.begin(), t.end());
    printf("%s %.1f %.0f spread %.1f-%.1f\n", cs.name, t[t.size() / 2], 1e9 / t[t.size() / 2], t.front(), t.back());
    fflush(stdout);
  }
  GLenum e = glGetError();
  printf("glerror 0x%x\n", e);
  return e != GL_NO_ERROR;
}

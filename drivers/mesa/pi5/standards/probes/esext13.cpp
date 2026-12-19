// Pi 5 standards lane: GPU check for EXT_shader_pixel_local_storage on v3d (pls.patch).
// 32x32 RGBA8 FBO. With PLS enabled:
//  pass 1: PLS out block {rgba8 a; r32ui n; r11f_g11f_b10f f; rg16f h}: write per-pixel values from gl_FragCoord;
//  pass 2: inout block: add 1 to n and 0.25 to a.g over the left half only (preserving words not changed);
//  pass 3: PLS in block -> colour: encode n, a, f, h checks into the output colour (green = all match).
// Also checks the strings/limits and that enabling PLS on a multisampled FBO is INVALID_OPERATION.
// Prints ESEXT13 pass=N fail=M skip=K.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstring>
#define PLS_ENABLE 0x8F64
#define PLS_SIZE 0x8F63 /* MAX_..._FAST_SIZE_EXT */
static int np, nf, ns;
static void res(const char *n, bool ok, const char *d) { printf("%s %s %s\n", ok ? "PASS" : "FAIL", n, d); ok ? np++ : nf++; }
static bool has(const char *e) { const char *s = (const char *)glGetString(GL_EXTENSIONS); return s && strstr(s, e); }
static char logbuf[4096];
static GLuint prog(const char *fs) {
  static const char *vs = "#version 300 es\nin vec2 a; void main(){ gl_Position = vec4(a, 0., 1.); }";
  GLuint p = glCreateProgram();
  for (int i = 0; i < 2; i++) {
    GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); glShaderSource(s, 1, i ? &fs : &vs, nullptr); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); if (!ok) glGetShaderInfoLog(s, 1000, nullptr, logbuf + strlen(logbuf)); glAttachShader(p, s);
  }
  glBindAttribLocation(p, 0, "a"); glLinkProgram(p); GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) glGetProgramInfoLog(p, 1000, nullptr, logbuf + strlen(logbuf));
  return ok ? p : 0;
}
#define HDR "#version 300 es\n#extension GL_EXT_shader_pixel_local_storage : require\nprecision highp float;\n"
#define BLOCK "{ layout(rgba8) mediump vec4 a; layout(r32ui) highp uint n; layout(r11f_g11f_b10f) mediump vec3 f; layout(rg16f) mediump vec2 h; } pls;\n"
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_SURFACELESS_MESA, (void *)EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(d, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  if (!has("GL_EXT_shader_pixel_local_storage")) { printf("SKIP pls\nESEXT13 pass=0 fail=0 skip=1\n"); return 0; }
  char dd[6000];
  GLint sz = 0, fsz = 0; glGetIntegerv(PLS_SIZE, &sz); glGetIntegerv(0x8F67 /* MAX_SHADER_PIXEL_LOCAL_STORAGE_SIZE_EXT */, &fsz);
  GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 32, 32);
  GLuint f; glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
  glViewport(0, 0, 32, 32); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
  // Pass 1 values: a = (x/32, y/32, 0.5, 1), n = x*1000+y, f = (x/8, y/8, 2), h = (x, -y)
  GLuint p1 = prog(HDR "__pixel_local_outEXT P " BLOCK
    "void main(){ ivec2 q = ivec2(gl_FragCoord.xy); pls.a = vec4(vec2(q) / 32., .5, 1.); pls.n = uint(q.x * 1000 + q.y);"
    " pls.f = vec3(vec2(q) / 8., 2.); pls.h = vec2(float(q.x), -float(q.y)); }");
  GLuint p2 = prog(HDR "__pixel_localEXT P " BLOCK
    "void main(){ if (gl_FragCoord.x < 16.) { pls.n += 1u; pls.a.g += .25; } }");
  GLuint p3 = prog(HDR "__pixel_local_inEXT P " BLOCK "out vec4 o;\n"
    "void main(){ ivec2 q = ivec2(gl_FragCoord.xy); bool left = q.x < 16;"
    " uint wn = uint(q.x * 1000 + q.y) + (left ? 1u : 0u); vec4 wa = vec4(vec2(q) / 32., .5, 1.); if (left) wa.g += .25;"
    " bool ok_n = pls.n == wn; bool ok_a = all(lessThan(abs(pls.a - wa), vec4(1.5 / 255.)));"
    " bool ok_f = all(lessThan(abs(pls.f - vec3(vec2(q) / 8., 2.)), vec3(0.07)));"
    " bool ok_h = pls.h == vec2(float(q.x), -float(q.y));"
    " o = vec4(ok_n ? 0. : 1., (ok_n && ok_a && ok_f && ok_h) ? 1. : 0., ok_a ? 0. : 1., (ok_f ? .5 : 0.) + (ok_h ? .5 : 0.)); }");
  static const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad); glEnableVertexAttribArray(0);
  glEnable(PLS_ENABLE); GLenum ee = glGetError();
  if (p1) { glUseProgram(p1); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
  if (p2) { glUseProgram(p2); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
  glFlush(); // force a job split: PLS must survive the TLB store/load
  if (p3) { glUseProgram(p3); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
  glDisable(PLS_ENABLE); GLenum de = glGetError();
  static unsigned char px[32 * 32 * 4]; glReadPixels(0, 0, 32, 32, GL_RGBA, GL_UNSIGNED_BYTE, px);
  int good = 0, bn = 0, ba = 0, bfh = 0, first = -1;
  for (int i = 0; i < 32 * 32; i++) {
    const unsigned char *q = px + i * 4; if (q[1] == 255) good++; else if (first < 0) first = i;
    if (q[0]) bn++; if (q[2]) ba++; if (q[3] != 255) bfh++;
  }
  snprintf(dd, sizeof dd, "size=%d max=%d enable_err=0x%x end_err=0x%x good=%d/1024 bad_n=%d bad_a=%d bad_f_or_h=%d first_bad=%d progs=%d,%d,%d %s",
           sz, fsz, ee, de, good, bn, ba, bfh, first, p1 != 0, p2 != 0, p3 != 0, logbuf);
  res("pls_three_pass", p1 && p2 && p3 && !ee && !de && good == 1024, dd);
  // Enabling on a multisampled FBO must fail.
  GLuint rb; glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb); glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, 8, 8);
  GLuint fm; glGenFramebuffers(1, &fm); glBindFramebuffer(GL_FRAMEBUFFER, fm); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
  glEnable(PLS_ENABLE); GLenum me = glGetError(); glDisable(PLS_ENABLE); glGetError();
  snprintf(dd, sizeof dd, "msaa_enable=0x%x (want 0x502)", me);
  res("pls_msaa_refused", me == GL_INVALID_OPERATION, dd);
  printf("ESEXT13 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}

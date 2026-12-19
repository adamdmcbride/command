// Pi 5 standards lane: GPU check for esext11 (vendor aliases of ES3 core):
// ANGLE_framebuffer_blit, ANGLE_framebuffer_multisample, ANGLE_instanced_arrays, ANGLE_texture_usage,
// APPLE_framebuffer_multisample (incl. ResolveMultisampleFramebufferAPPLE). Prints ESEXT11 pass=N fail=M skip=K.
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
#define READ_FB 0x8CA8
#define DRAW_FB 0x8CA9
static GLuint fb_rb(GLuint rb) {
  GLuint f; glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb); return f;
}
static GLuint rb_new(int samples, void (*ms)(GLenum, GLsizei, GLenum, GLsizei, GLsizei), int w, int h) {
  GLuint r; glGenRenderbuffers(1, &r); glBindRenderbuffer(GL_RENDERBUFFER, r);
  if (samples) ms(GL_RENDERBUFFER, samples, 0x8058, w, h); else glRenderbufferStorage(GL_RENDERBUFFER, 0x8058, w, h);
  return r;
}
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_SURFACELESS_MESA, (void *)EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(d, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  char dd[512]; unsigned char o[4];
  typedef void (*MS)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);
  typedef void (*BL)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
  if (!has("GL_ANGLE_framebuffer_blit") || !has("GL_ANGLE_framebuffer_multisample")) { printf("SKIP angle_fb\n"); ns++; } else {
    auto ms = gp<MS>("glRenderbufferStorageMultisampleANGLE"); auto bl = gp<BL>("glBlitFramebufferANGLE");
    GLuint fm = fb_rb(rb_new(4, ms, 8, 8)); glClearColor(0, 1, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    GLuint fs = fb_rb(rb_new(0, ms, 8, 8));
    glBindFramebuffer(READ_FB, fm); glBindFramebuffer(DRAW_FB, fs); bl(0, 0, 8, 8, 0, 0, 8, 8, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    GLenum e = glGetError(); glBindFramebuffer(GL_FRAMEBUFFER, fs); glReadPixels(4, 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, o);
    snprintf(dd, sizeof dd, "entries=%d,%d err=0x%x resolved=%d,%d,%d (want 0,255,0)", ms != nullptr, bl != nullptr, e, o[0], o[1], o[2]);
    res("angle_framebuffer_blit_multisample", ms && bl && !e && o[1] == 255 && o[0] == 0, dd);
  }
  if (!has("GL_ANGLE_instanced_arrays")) { printf("SKIP angle_instanced\n"); ns++; } else {
    auto da = gp<void (*)(GLenum, GLint, GLsizei, GLsizei)>("glDrawArraysInstancedANGLE");
    auto dv = gp<void (*)(GLuint, GLuint)>("glVertexAttribDivisorANGLE");
    GLuint r = rb_new(0, nullptr, 4, 1); fb_rb(r); glViewport(0, 0, 4, 1); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    const char *vs = "attribute vec2 pos; attribute float off; void main(){ gl_Position = vec4(pos.x * .5 + off, pos.y, 0., 1.); }";
    const char *fs = "precision mediump float; void main(){ gl_FragColor = vec4(1., 0., 0., 1.); }";
    GLuint p = glCreateProgram();
    for (int i = 0; i < 2; i++) { GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); glShaderSource(s, 1, i ? &fs : &vs, nullptr); glCompileShader(s); glAttachShader(p, s); }
    glBindAttribLocation(p, 0, "pos"); glBindAttribLocation(p, 1, "off"); glLinkProgram(p); glUseProgram(p);
    static const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1}; static const float offs[] = {-.5f, .5f}; // two half-width quads cover all 4 pixels
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad); glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 0, offs); glEnableVertexAttribArray(1);
    if (dv) dv(1, 1); if (da) da(GL_TRIANGLE_STRIP, 0, 4, 2); if (dv) dv(1, 0);
    unsigned char row[16]; glReadPixels(0, 0, 4, 1, GL_RGBA, GL_UNSIGNED_BYTE, row); GLenum e = glGetError();
    snprintf(dd, sizeof dd, "entries=%d,%d err=0x%x reds=%d,%d,%d,%d (want all 255)", da != nullptr, dv != nullptr, e, row[0], row[4], row[8], row[12]);
    res("angle_instanced_arrays", da && dv && !e && row[0] == 255 && row[4] == 255 && row[8] == 255 && row[12] == 255, dd);
  }
  if (!has("GL_ANGLE_texture_usage")) { printf("SKIP angle_texture_usage\n"); ns++; } else {
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); GLint v0 = -1, v1 = -1;
    glGetTexParameteriv(GL_TEXTURE_2D, 0x93A2, &v0); glTexParameteri(GL_TEXTURE_2D, 0x93A2, 0x93A3); glGetTexParameteriv(GL_TEXTURE_2D, 0x93A2, &v1);
    GLenum e0 = glGetError(); glTexParameteri(GL_TEXTURE_2D, 0x93A2, GL_RGBA); GLenum e1 = glGetError();
    snprintf(dd, sizeof dd, "default=0x%x set=0x%x err=0x%x bad_value=0x%x (want 0x500)", v0, v1, e0, e1);
    res("angle_texture_usage", v0 == 0 && v1 == 0x93A3 && !e0 && e1 == GL_INVALID_ENUM, dd);
  }
  if (!has("GL_APPLE_framebuffer_multisample")) { printf("SKIP apple_fb_multisample\n"); ns++; } else {
    auto ms = gp<MS>("glRenderbufferStorageMultisampleAPPLE"); auto rs = gp<void (*)(void)>("glResolveMultisampleFramebufferAPPLE");
    GLuint fm = fb_rb(rb_new(4, ms, 8, 8)); glClearColor(0, 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT);
    GLuint fs = fb_rb(rb_new(0, ms, 8, 8)); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(READ_FB, fm); glBindFramebuffer(DRAW_FB, fs);
    glEnable(GL_SCISSOR_TEST); glScissor(0, 0, 4, 8); if (rs) rs(); glDisable(GL_SCISSOR_TEST); GLenum e0 = glGetError();
    unsigned char in[4], out[4]; glBindFramebuffer(GL_FRAMEBUFFER, fs);
    glReadPixels(1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, in); glReadPixels(6, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out);
    glBindFramebuffer(READ_FB, fs); glBindFramebuffer(DRAW_FB, fs); if (rs) rs(); GLenum e1 = glGetError(); // read not multisampled
    snprintf(dd, sizeof dd, "entries=%d,%d err=0x%x inside_scissor_blue=%d outside_blue=%d (want 255,0) single_read=0x%x (want 0x502)",
             ms != nullptr, rs != nullptr, e0, in[2], out[2], e1);
    res("apple_framebuffer_multisample", ms && rs && !e0 && in[2] == 255 && out[2] == 0 && e1 == GL_INVALID_OPERATION, dd);
  }
  printf("ESEXT11 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}

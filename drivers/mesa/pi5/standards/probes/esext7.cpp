// Pi 5 standards lane: GPU check for EXT_framebuffer_blit_layers on an ES 3.2 context. Two 4-layer RGBA8 2D array
// textures attached layered (glFramebufferTextureEXT); each source layer is cleared to its own colour.
// BlitFramebufferLayersEXT must copy every layer; BlitFramebufferLayerEXT must copy layer 2 into layer 0 only.
// Also the errors: layer counts differ (INVALID_OPERATION), layer out of range (INVALID_VALUE).
// Prints ESEXT7 pass=N fail=M skip=K.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstring>
static int np, nf, ns;
static void res(const char *n, bool ok, const char *d) { printf("%s %s %s\n", ok ? "PASS" : "FAIL", n, d); ok ? np++ : nf++; }
static bool has(const char *e) { const char *s = (const char *)glGetString(GL_EXTENSIONS); return s && strstr(s, e); }
template <class T> static T gp(const char *n) { return (T)eglGetProcAddress(n); }
static const unsigned char col[4][4] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {255, 255, 0, 255}};
static GLuint arr(int layers) {
  GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D_ARRAY, t);
  glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA8, 8, 8, layers); return t;
}
static GLuint fbo(GLuint tex) {
  GLuint f; glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f);
  glFramebufferTexture(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex, 0); return f;
}
static void layer_fill(GLuint tex, int layers, bool src) {
  GLuint f; glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f);
  for (int l = 0; l < layers; l++) {
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex, 0, l);
    if (src) glClearColor(col[l][0] / 255.f, col[l][1] / 255.f, col[l][2] / 255.f, 1); else glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
  }
  glDeleteFramebuffers(1, &f);
}
static void layer_read(GLuint tex, int l, unsigned char *o) {
  GLuint f; glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f);
  glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex, 0, l);
  glReadPixels(3, 3, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, o); glDeleteFramebuffers(1, &f);
}
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(d, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  char dd[512]; unsigned char o[4];
  if (!has("GL_EXT_framebuffer_blit_layers")) { printf("SKIP framebuffer_blit_layers\n"); ns++; }
  else {
    auto all = gp<void (*)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)>("glBlitFramebufferLayersEXT");
    auto one = gp<void (*)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)>("glBlitFramebufferLayerEXT");
    GLuint s = arr(4), t = arr(4), t3 = arr(3);
    layer_fill(s, 4, true); layer_fill(t, 4, false);
    GLuint rf = fbo(s), df = fbo(t);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, rf); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, df);
    if (all) all(0, 0, 8, 8, 0, 0, 8, 8, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    GLenum e = glGetError(); int good = 0;
    for (int l = 0; l < 4; l++) { layer_read(t, l, o); good += !memcmp(o, col[l], 4); }
    snprintf(dd, sizeof dd, "entry=%d layers_ok=%d/4 err=0x%x", all != nullptr, good, e); res("blit_layers_all", all && good == 4 && !e, dd);

    layer_fill(t, 4, false);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, rf); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, df);
    if (one) one(0, 0, 8, 8, 2, 0, 0, 8, 8, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    e = glGetError(); unsigned char o1[4], o2[4];
    layer_read(t, 0, o); layer_read(t, 1, o1); layer_read(t, 2, o2);
    bool ok = !memcmp(o, col[2], 4) && !o1[0] && !o1[1] && !o1[2] && !o2[0] && !o2[1] && !o2[2];
    snprintf(dd, sizeof dd, "entry=%d dst0=%d,%d,%d dst1=%d,%d,%d dst2=%d,%d,%d err=0x%x", one != nullptr, o[0], o[1], o[2], o1[0], o1[1], o1[2],
             o2[0], o2[1], o2[2], e);
    res("blit_layer_2_to_0", one && ok && !e, dd);

    GLuint df3 = fbo(t3);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, rf); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, df3);
    if (all) all(0, 0, 8, 8, 0, 0, 8, 8, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    GLenum e1 = glGetError();
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, df);
    if (one) one(0, 0, 8, 8, 4, 0, 0, 8, 8, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    GLenum e2 = glGetError();
    if (one) one(0, 0, 8, 8, -1, 0, 0, 8, 8, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    GLenum e3 = glGetError();
    snprintf(dd, sizeof dd, "count_mismatch=0x%x (want 0x502) layer4=0x%x layer-1=0x%x (want 0x501)", e1, e2, e3);
    res("blit_layers_errors", e1 == GL_INVALID_OPERATION && e2 == GL_INVALID_VALUE && e3 == GL_INVALID_VALUE, dd);
  }
  printf("ESEXT7 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}

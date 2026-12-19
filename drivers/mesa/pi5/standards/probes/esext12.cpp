// Pi 5 standards lane: GPU check for EXT_multiview_texture_multisample (mvms.patch).
// A 4x 2D multisample array with 2 layers is attached with FramebufferTextureMultiviewOVR (2 views). One draw
// writes R=(view+1)*0.4 from gl_ViewID_OVR over the whole target; each layer is resolved by blitting a single-layer
// multisample FBO into an RGBA8 FBO, and the centre pixel must be 102 (view 0) and 204 (view 1).
// Also: level 1 -> INVALID_VALUE. Prints ESEXT12 pass=N fail=M skip=K.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
typedef void (*FTMV)(GLenum, GLenum, GLuint, GLint, GLint, GLsizei);
static bool has(const char *e) { const char *s = (const char *)glGetString(GL_EXTENSIONS); return s && strstr(s, e); }
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_SURFACELESS_MESA, (void *)EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(d, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  if (!has("GL_EXT_multiview_texture_multisample") || !has("GL_OVR_multiview2")) { printf("SKIP mvms\nESEXT12 pass=0 fail=0 skip=1\n"); return 0; }
  auto ftmv = (FTMV)eglGetProcAddress("glFramebufferTextureMultiviewOVR");
  GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D_MULTISAMPLE_ARRAY, t);
  glTexStorage3DMultisample(GL_TEXTURE_2D_MULTISAMPLE_ARRAY, 4, GL_RGBA8, 16, 16, 2, GL_TRUE);
  GLuint f; glGenFramebuffers(1, &f); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, f);
  ftmv(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, t, 1, 0, 2); GLenum lvl = glGetError();
  ftmv(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, t, 0, 0, 2); GLenum att = glGetError();
  GLenum st = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
  const char *vs = "#version 300 es\n#extension GL_OVR_multiview2 : require\nlayout(num_views=2) in;\nin vec2 a; void main(){ gl_Position = vec4(a, 0., 1.); }";
  const char *fs = "#version 300 es\n#extension GL_OVR_multiview2 : require\nprecision mediump float; out vec4 o; void main(){ o = vec4(float(gl_ViewID_OVR + 1u) * 0.4, 0., 0., 1.); }";
  GLuint p = glCreateProgram(); char log[1024] = "";
  for (int i = 0; i < 2; i++) { GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); glShaderSource(s, 1, i ? &fs : &vs, nullptr); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); if (!ok) glGetShaderInfoLog(s, 500, nullptr, log + strlen(log)); glAttachShader(p, s); }
  glBindAttribLocation(p, 0, "a"); glLinkProgram(p); glUseProgram(p);
  static const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad); glEnableVertexAttribArray(0);
  glViewport(0, 0, 16, 16); glClearColor(0, 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  GLenum de = glGetError();
  unsigned char px[2][4];
  GLuint rt; glGenTextures(1, &rt); glBindTexture(GL_TEXTURE_2D, rt); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 16, 16);
  GLuint rf, df; glGenFramebuffers(1, &rf); glGenFramebuffers(1, &df);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, df); glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt, 0);
  for (int l = 0; l < 2; l++) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, rf); glFramebufferTextureLayer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, t, 0, l);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, df); glBlitFramebuffer(0, 0, 16, 16, 0, 0, 16, 16, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, df); glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px[l]);
  }
  GLenum re = glGetError();
  bool ok = lvl == GL_INVALID_VALUE && !att && st == GL_FRAMEBUFFER_COMPLETE && !de && !re &&
            abs(px[0][0] - 102) <= 1 && abs(px[1][0] - 204) <= 1 && px[0][2] == 0 && px[1][2] == 0;
  printf("%s mvms level1=0x%x (want 0x501) attach=0x%x status=0x%x draw=0x%x read=0x%x view0=%d,%d,%d (want 102,0,0) view1=%d,%d,%d (want 204,0,0) %s\n",
         ok ? "PASS" : "FAIL", lvl, att, st, de, re, px[0][0], px[0][1], px[0][2], px[1][0], px[1][1], px[1][2], log);
  printf("ESEXT12 pass=%d fail=%d skip=0\n", ok, !ok);
  return ok ? 0 : 1;
}

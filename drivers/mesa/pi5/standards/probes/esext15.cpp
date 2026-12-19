// Pi 5 standards lane: GPU check for EXT_multiview_tessellation_geometry_shader (mvts.patch).
// 2-view RGBA8 TEXTURE_2D_ARRAY (16x16x2). Each case draws a full-screen pair of triangles whose colour depends on
// gl_ViewID_OVR (red = 80 + 100 * view) and then reads each layer back through a single-layer framebuffer.
//   gs:      VS + GS (passthrough triangle, colour from gl_ViewID_OVR in the GS)
//   tess:    VS + TCS + TES (triangle patches, colour from gl_ViewID_OVR in the TES)
//   tess_gs: VS + TCS + TES + GS (colour from gl_ViewID_OVR in the TCS, carried through)
// Also checks the draw is not refused (glGetError) and that XFB + multiview is still refused (INVALID_OPERATION).
// Prints ESEXT15 pass=N fail=M skip=K.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <cstdio>
#include <cstring>
typedef void (*PFN_MV)(GLenum, GLenum, GLuint, GLint, GLint, GLsizei);
static int np, nf, ns;
static void res(const char *n, bool ok, const char *d) { printf("%s %s %s\n", ok ? "PASS" : "FAIL", n, d); ok ? np++ : nf++; }
static bool has(const char *e) { const char *s = (const char *)glGetString(GL_EXTENSIONS); return s && strstr(s, e); }
static GLuint sh(GLenum t, const char *src) {
  GLuint s = glCreateShader(t); glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
  GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char l[1024]; glGetShaderInfoLog(s, sizeof l, nullptr, l); printf("compile: %s\n", l); }
  return s;
}
static GLuint link(const char *vs, const char *tcs, const char *tes, const char *gs, const char *fs) {
  GLuint p = glCreateProgram();
  glAttachShader(p, sh(GL_VERTEX_SHADER, vs));
  if (tcs) glAttachShader(p, sh(GL_TESS_CONTROL_SHADER, tcs));
  if (tes) glAttachShader(p, sh(GL_TESS_EVALUATION_SHADER, tes));
  if (gs) glAttachShader(p, sh(GL_GEOMETRY_SHADER, gs));
  glAttachShader(p, sh(GL_FRAGMENT_SHADER, fs));
  glBindAttribLocation(p, 0, "a"); glLinkProgram(p);
  GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) { char l[1024]; glGetProgramInfoLog(p, sizeof l, nullptr, l); printf("link: %s\n", l); return 0; }
  return p;
}
#define HDR "#version 320 es\n#extension GL_OVR_multiview : require\n#extension GL_EXT_multiview_tessellation_geometry_shader : require\n"
static const char *VS = HDR "layout(num_views = 2) in;\nin vec2 a; void main(){ gl_Position = vec4(a, 0., 1.); }";
static const char *FS = "#version 320 es\nprecision mediump float; in float c; out vec4 o; void main(){ o = vec4(c, 0., 0., 1.); }";
static const char *GS = HDR "layout(triangles) in; layout(triangle_strip, max_vertices = 3) out; out float c;\n"
  "void main(){ for (int i = 0; i < 3; i++) { gl_Position = gl_in[i].gl_Position; c = (80. + 100. * float(gl_ViewID_OVR)) / 255.; EmitVertex(); } EndPrimitive(); }";
static const char *TCS = HDR "layout(vertices = 3) out;\n"
  "void main(){ gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position;\n"
  " gl_TessLevelOuter[0] = 2.; gl_TessLevelOuter[1] = 2.; gl_TessLevelOuter[2] = 2.; gl_TessLevelInner[0] = 2.; }";
static const char *TCSC = HDR "layout(vertices = 3) out; patch out float pc;\n"
  "void main(){ gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position; pc = (80. + 100. * float(gl_ViewID_OVR)) / 255.;\n"
  " gl_TessLevelOuter[0] = 2.; gl_TessLevelOuter[1] = 2.; gl_TessLevelOuter[2] = 2.; gl_TessLevelInner[0] = 2.; }";
static const char *TES = HDR "layout(triangles) in; out float c;\n"
  "void main(){ gl_Position = gl_TessCoord.x * gl_in[0].gl_Position + gl_TessCoord.y * gl_in[1].gl_Position + gl_TessCoord.z * gl_in[2].gl_Position;\n"
  " c = (80. + 100. * float(gl_ViewID_OVR)) / 255.; }";
static const char *TESP = HDR "layout(triangles) in; patch in float pc; out float tc;\n"
  "void main(){ gl_Position = gl_TessCoord.x * gl_in[0].gl_Position + gl_TessCoord.y * gl_in[1].gl_Position + gl_TessCoord.z * gl_in[2].gl_Position; tc = pc; }";
static const char *GSP = HDR "layout(triangles) in; layout(triangle_strip, max_vertices = 3) out; in float tc[]; out float c;\n"
  "void main(){ for (int i = 0; i < 3; i++) { gl_Position = gl_in[i].gl_Position; c = tc[i]; EmitVertex(); } EndPrimitive(); }";
static GLuint tex, fmv, fl;
static void check(const char *name, GLuint prog, bool patches) {
  if (!prog) { res(name, false, "link failed"); return; }
  glBindFramebuffer(GL_FRAMEBUFFER, fmv); glViewport(0, 0, 16, 16);
  glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
  glUseProgram(prog);
  const float v[] = {-1, -1, 1, -1, -1, 1, -1, 1, 1, -1, 1, 1};
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, v); glEnableVertexAttribArray(0);
  if (patches) glPatchParameteri(GL_PATCH_VERTICES, 3);
  glDrawArrays(patches ? GL_PATCHES : GL_TRIANGLES, 0, 6);
  GLenum err = glGetError();
  int good[2] = {0, 0};
  static unsigned char px[16 * 16 * 4];
  for (int l = 0; l < 2; l++) {
    glBindFramebuffer(GL_FRAMEBUFFER, fl); glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex, 0, l);
    glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, px);
    int want = 80 + 100 * l;
    for (int i = 0; i < 256; i++) if (px[i * 4] >= want - 2 && px[i * 4] <= want + 2) good[l]++;
  }
  char d[160]; snprintf(d, sizeof d, "err=0x%x layer0=%d/256 layer1=%d/256", err, good[0], good[1]);
  res(name, !err && good[0] == 256 && good[1] == 256, d);
}
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, (void *)EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(dpy, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  if (!has("GL_EXT_multiview_tessellation_geometry_shader")) { printf("SKIP mvts\nESEXT15 pass=0 fail=0 skip=1\n"); return 0; }
  auto mv = (PFN_MV)eglGetProcAddress("glFramebufferTextureMultiviewOVR");
  glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D_ARRAY, tex); glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA8, 16, 16, 2);
  glGenFramebuffers(1, &fmv); glBindFramebuffer(GL_FRAMEBUFFER, fmv); mv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex, 0, 0, 2);
  glGenFramebuffers(1, &fl);
  check("mvts_gs", link(VS, nullptr, nullptr, GS, FS), false);
  check("mvts_tess", link(VS, TCS, TES, nullptr, FS), true);
  check("mvts_tess_gs", link(VS, TCSC, TESP, GSP, FS), true);
  // Transform feedback with multiview stays refused.
  GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, VS)); glAttachShader(p, sh(GL_FRAGMENT_SHADER,
    "#version 320 es\nprecision mediump float; out vec4 o; void main(){ o = vec4(1.); }"));
  const char *vary = "gl_Position"; glTransformFeedbackVaryings(p, 1, &vary, GL_INTERLEAVED_ATTRIBS); glBindAttribLocation(p, 0, "a"); glLinkProgram(p);
  GLuint xb; glGenBuffers(1, &xb); glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, xb); glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, 4096, nullptr, GL_STATIC_DRAW);
  glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, xb);
  glBindFramebuffer(GL_FRAMEBUFFER, fmv); glUseProgram(p); glGetError();
  glBeginTransformFeedback(GL_TRIANGLES); glDrawArrays(GL_TRIANGLES, 0, 3); GLenum e = glGetError(); glEndTransformFeedback();
  char d[64]; snprintf(d, sizeof d, "err=0x%x (want 0x502)", e);
  res("mvts_xfb_refused", e == GL_INVALID_OPERATION, d);
  printf("ESEXT15 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}

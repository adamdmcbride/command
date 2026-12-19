// vaegl: VA-API surface -> EGL/GL zero copy on one device (dma-buf, no CPU copy of the pixels).
// LIBS: -ldl -lva -lva-drm
// An NV12 VA surface gets a known pattern (vaPutImage), is exported with vaExportSurfaceHandle
// (DRM_PRIME_2), and imported into a surfaceless EGL OpenGL ES 3.2 context:
//   planes    : luma as DRM R8 and chroma as DRM GR88 EGLImages, texelFetch -> exact bytes;
//   external  : the whole NV12 buffer as one EGLImage on GL_TEXTURE_EXTERNAL_OES, sampled with
//               samplerExternalOES (driver YUV->RGB, BT.601 narrow range), compared within 3/255;
//   vpp       : the VA video processor (VEBOX/VPP) writes a second surface, which is imported
//               the same way, so the GPU-produced pixels are read through GL with no copy.
// One PASS/FAIL line per test and a RESULT line.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#define GL_GLES_PROTOTYPES 0
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <dlfcn.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <unistd.h>
#include <va/va.h>
#include <va/va_drm.h>
#include <va/va_drmcommon.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#define GLF(X)                                                                                     \
  X(PFNGLGETSTRINGPROC, glGetString) X(PFNGLGETERRORPROC, glGetError)                              \
  X(PFNGLCREATESHADERPROC, glCreateShader) X(PFNGLSHADERSOURCEPROC, glShaderSource)                \
  X(PFNGLCOMPILESHADERPROC, glCompileShader) X(PFNGLGETSHADERIVPROC, glGetShaderiv)                \
  X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) X(PFNGLCREATEPROGRAMPROC, glCreateProgram)      \
  X(PFNGLATTACHSHADERPROC, glAttachShader) X(PFNGLLINKPROGRAMPROC, glLinkProgram)                  \
  X(PFNGLGETPROGRAMIVPROC, glGetProgramiv) X(PFNGLUSEPROGRAMPROC, glUseProgram)                    \
  X(PFNGLGENTEXTURESPROC, glGenTextures) X(PFNGLBINDTEXTUREPROC, glBindTexture)                    \
  X(PFNGLTEXPARAMETERIPROC, glTexParameteri) X(PFNGLACTIVETEXTUREPROC, glActiveTexture)            \
  X(PFNGLTEXSTORAGE2DPROC, glTexStorage2D) X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers)          \
  X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) \
  X(PFNGLVIEWPORTPROC, glViewport) X(PFNGLDRAWARRAYSPROC, glDrawArrays)                            \
  X(PFNGLREADPIXELSPROC, glReadPixels) X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation)        \
  X(PFNGLUNIFORM1IPROC, glUniform1i) X(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays)                \
  X(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray) X(PFNGLFINISHPROC, glFinish)                      \
  X(PFNGLDELETETEXTURESPROC, glDeleteTextures)                                                     \
  X(PFNGLEGLIMAGETARGETTEXTURE2DOESPROC, glEGLImageTargetTexture2DOES)
#define DECL(T, n) static T n;
GLF(DECL)
static PFNEGLCREATEIMAGEKHRPROC eglCreateImageKHR;
static PFNEGLDESTROYIMAGEKHRPROC eglDestroyImageKHR;
static EGLDisplay dpy;
static VADisplay va;
static bool have_modifiers;
static const int W = 256, H = 128;

static uint8_t Y(int x, int y) { return (uint8_t)(16 + ((x * 3 + y * 5) % 220)); }
static uint8_t U(int cx, int cy) { return (uint8_t)(64 + ((cx + cy) & 127)); }
static uint8_t V(int cx, int cy) { return (uint8_t)(192 - ((cx ^ cy) & 127)); }

static GLuint program(const char *fs) {
  const char *vs = "#version 320 es\nvoid main(){ vec2 p = vec2(float((gl_VertexID & 1) * 4 - 1),"
                   " float((gl_VertexID & 2) * 2 - 1)); gl_Position = vec4(p, 0.0, 1.0); }";
  GLuint p = glCreateProgram();
  for (auto [t, s] : {std::pair{GL_VERTEX_SHADER, vs}, std::pair{GL_FRAGMENT_SHADER, fs}}) {
    GLuint sh = glCreateShader(t); glShaderSource(sh, 1, &s, nullptr); glCompileShader(sh);
    GLint ok; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[2048]; glGetShaderInfoLog(sh, sizeof log, nullptr, log); std::printf("  shader: %s\n", log); return 0; }
    glAttachShader(p, sh);
  }
  glLinkProgram(p); GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
  return ok ? p : 0;
}

// Draw a fullscreen triangle into a fresh RGBA8 target and read it back.
static std::vector<uint8_t> render(GLuint prog) {
  // the target is made on its own texture unit, so the sampled units keep their bindings
  GLuint rt, fb; glGenTextures(1, &rt); glActiveTexture(GL_TEXTURE7); glBindTexture(GL_TEXTURE_2D, rt);
  glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
  glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt, 0);
  glViewport(0, 0, W, H); glUseProgram(prog); glDrawArrays(GL_TRIANGLES, 0, 3);
  std::vector<uint8_t> px(W * H * 4); glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
  glDeleteTextures(1, &rt);
  return px;
}

static VASurfaceID make_surface(bool fill) {
  VASurfaceID s; VASurfaceAttrib a{};
  a.type = VASurfaceAttribPixelFormat; a.flags = VA_SURFACE_ATTRIB_SETTABLE;
  a.value.type = VAGenericValueTypeInteger; a.value.value.i = VA_FOURCC_NV12;
  if (vaCreateSurfaces(va, VA_RT_FORMAT_YUV420, W, H, &s, 1, &a, 1)) return VA_INVALID_SURFACE;
  if (!fill) return s;
  VAImageFormat f{}; f.fourcc = VA_FOURCC_NV12; f.byte_order = VA_LSB_FIRST; f.bits_per_pixel = 12;
  VAImage img; if (vaCreateImage(va, &f, W, H, &img)) return VA_INVALID_SURFACE;
  uint8_t *m; vaMapBuffer(va, img.buf, (void **)&m);
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) m[img.offsets[0] + y * img.pitches[0] + x] = Y(x, y);
  for (int y = 0; y < H / 2; y++) for (int x = 0; x < W / 2; x++) {
    m[img.offsets[1] + y * img.pitches[1] + 2 * x] = U(x, y);
    m[img.offsets[1] + y * img.pitches[1] + 2 * x + 1] = V(x, y);
  }
  vaUnmapBuffer(va, img.buf);
  VAStatus st = vaPutImage(va, s, img.image_id, 0, 0, W, H, 0, 0, W, H);
  vaDestroyImage(va, img.image_id);
  if (st) { std::printf("  vaPutImage %d\n", st); return VA_INVALID_SURFACE; }
  vaSyncSurface(va, s);
  return s;
}

struct Export { VADRMPRIMESurfaceDescriptor d{}; bool ok = false; };
static Export export_surface(VASurfaceID s, bool separate) {
  Export e;
  VAStatus st = vaExportSurfaceHandle(va, s, VA_SURFACE_ATTRIB_MEM_TYPE_DRM_PRIME_2,
                                      VA_EXPORT_SURFACE_READ_ONLY |
                                          (separate ? VA_EXPORT_SURFACE_SEPARATE_LAYERS : VA_EXPORT_SURFACE_COMPOSED_LAYERS),
                                      &e.d);
  if (st) { std::printf("  vaExportSurfaceHandle %d (%s)\n", st, vaErrorStr(st)); return e; }
  e.ok = true;
  return e;
}
static void close_export(Export &e) { for (uint32_t i = 0; i < e.d.num_objects; i++) close(e.d.objects[i].fd); }

static EGLImageKHR import(const Export &e, uint32_t layer, uint32_t w, uint32_t h, int yuv) {
  const auto &L = e.d.layers[layer];
  std::vector<EGLint> a = {EGL_WIDTH, (EGLint)w, EGL_HEIGHT, (EGLint)h, EGL_LINUX_DRM_FOURCC_EXT, (EGLint)L.drm_format};
  static const EGLint fdk[] = {EGL_DMA_BUF_PLANE0_FD_EXT, EGL_DMA_BUF_PLANE1_FD_EXT, EGL_DMA_BUF_PLANE2_FD_EXT};
  static const EGLint ofk[] = {EGL_DMA_BUF_PLANE0_OFFSET_EXT, EGL_DMA_BUF_PLANE1_OFFSET_EXT, EGL_DMA_BUF_PLANE2_OFFSET_EXT};
  static const EGLint ptk[] = {EGL_DMA_BUF_PLANE0_PITCH_EXT, EGL_DMA_BUF_PLANE1_PITCH_EXT, EGL_DMA_BUF_PLANE2_PITCH_EXT};
  static const EGLint mlo[] = {EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE2_MODIFIER_LO_EXT};
  static const EGLint mhi[] = {EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT, EGL_DMA_BUF_PLANE2_MODIFIER_HI_EXT};
  for (uint32_t p = 0; p < L.num_planes; p++) {
    const auto &o = e.d.objects[L.object_index[p]];
    a.insert(a.end(), {fdk[p], o.fd, ofk[p], (EGLint)L.offset[p], ptk[p], (EGLint)L.pitch[p]});
    if (have_modifiers && o.drm_format_modifier != DRM_FORMAT_MOD_INVALID)
      a.insert(a.end(), {mlo[p], (EGLint)(o.drm_format_modifier & 0xffffffff), mhi[p], (EGLint)(o.drm_format_modifier >> 32)});
  }
  if (yuv) a.insert(a.end(), {EGL_YUV_COLOR_SPACE_HINT_EXT, EGL_ITU_REC601_EXT, EGL_SAMPLE_RANGE_HINT_EXT, EGL_YUV_NARROW_RANGE_EXT});
  a.push_back(EGL_NONE);
  EGLImageKHR im = eglCreateImageKHR(dpy, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, a.data());
  if (im == EGL_NO_IMAGE_KHR) std::printf("  eglCreateImageKHR layer %u fourcc %.4s failed\n", layer, (const char *)&L.drm_format);
  return im;
}

static GLuint tex_from(EGLImageKHR im, GLenum target, int unit) {
  GLuint t; glGenTextures(1, &t); glActiveTexture(GL_TEXTURE0 + unit); glBindTexture(target, t);
  glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glEGLImageTargetTexture2DOES(target, im);
  return t;
}

// Planes: exact bytes of luma (R8) and chroma (GR88) through texelFetch.
static bool check_planes(VASurfaceID s, bool (*expect)(int, int, const uint8_t *, int *), const char *what) {
  Export e = export_surface(s, true);
  if (!e.ok) return false;
  std::printf("  %s: %u objects, %u layers, layer0 %.4s, layer1 %.4s, modifier 0x%llx\n", what, e.d.num_objects,
              e.d.num_layers, (const char *)&e.d.layers[0].drm_format, (const char *)&e.d.layers[1].drm_format,
              (unsigned long long)e.d.objects[0].drm_format_modifier);
  EGLImageKHR iy = import(e, 0, W, H, 0), iuv = import(e, 1, W / 2, H / 2, 0);
  if (!iy || !iuv) { close_export(e); return false; }
  GLuint ty = tex_from(iy, GL_TEXTURE_2D, 0), tuv = tex_from(iuv, GL_TEXTURE_2D, 1);
  GLuint p = program("#version 320 es\nprecision highp float; uniform highp sampler2D ty, tuv; out vec4 o;\n"
                     "void main(){ ivec2 c = ivec2(gl_FragCoord.xy); float y = texelFetch(ty, c, 0).r;\n"
                     "  vec2 uv = texelFetch(tuv, c / 2, 0).rg; o = vec4(y, uv, 1.0); }");
  if (!p) return false;
  glUseProgram(p); glUniform1i(glGetUniformLocation(p, "ty"), 0); glUniform1i(glGetUniformLocation(p, "tuv"), 1);
  auto px = render(p);
  int bad = 0, first = -1;
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
    if (!expect(x, y, &px[(y * W + x) * 4], &first)) bad++;
  if (bad) std::printf("  %d of %d pixels wrong\n", bad, W * H);
  glDeleteTextures(1, &ty); glDeleteTextures(1, &tuv);
  eglDestroyImageKHR(dpy, iy); eglDestroyImageKHR(dpy, iuv); close_export(e);
  return bad == 0;
}

static bool expect_pattern(int x, int y, const uint8_t *p, int *first) {
  bool ok = p[0] == Y(x, y) && p[1] == U(x / 2, y / 2) && p[2] == V(x / 2, y / 2);
  if (!ok && *first < 0) { *first = 0; std::printf("  first wrong at %d,%d: %u %u %u want %u %u %u\n", x, y, p[0], p[1], p[2], Y(x, y), U(x / 2, y / 2), V(x / 2, y / 2)); }
  return ok;
}

static bool t_planes() {
  VASurfaceID s = make_surface(true); if (s == VA_INVALID_SURFACE) return false;
  bool ok = check_planes(s, expect_pattern, "export");
  vaDestroySurfaces(va, &s, 1);
  return ok;
}

static bool t_external() {
  VASurfaceID s = make_surface(true); if (s == VA_INVALID_SURFACE) return false;
  Export e = export_surface(s, false);
  if (!e.ok) return false;
  std::printf("  composed: layer0 %.4s with %u planes\n", (const char *)&e.d.layers[0].drm_format, e.d.layers[0].num_planes);
  EGLImageKHR im = import(e, 0, W, H, 1);
  if (!im) { close_export(e); return false; }
  GLuint t = tex_from(im, GL_TEXTURE_EXTERNAL_OES, 0);
  GLuint p = program("#version 320 es\n#extension GL_OES_EGL_image_external_essl3 : require\n"
                     "precision highp float; uniform highp samplerExternalOES t; out vec4 o;\n"
                     "void main(){ o = texture(t, gl_FragCoord.xy / vec2(" "256.0, 128.0" ")); }");
  if (!p) return false;
  glUseProgram(p); glUniform1i(glGetUniformLocation(p, "t"), 0);
  auto px = render(p);
  int bad = 0, maxd = 0;
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
    double yy = (Y(x, y) - 16) * 255.0 / 219.0, u = (U(x / 2, y / 2) - 128) * 255.0 / 224.0, v = (V(x / 2, y / 2) - 128) * 255.0 / 224.0;
    double rgb[3] = {yy + 1.402 * v, yy - 0.344136 * u - 0.714136 * v, yy + 1.772 * u};
    for (int c = 0; c < 3; c++) {
      int want = (int)std::lround(std::fmin(255.0, std::fmax(0.0, rgb[c])));
      int d = std::abs(px[(y * W + x) * 4 + c] - want);
      maxd = std::max(maxd, d);
      if (d > 3) bad++;
    }
  }
  std::printf("  BT.601 narrow -> RGB: max difference %d/255, %d channel values over 3\n", maxd, bad);
  glDeleteTextures(1, &t); eglDestroyImageKHR(dpy, im); close_export(e); vaDestroySurfaces(va, &s, 1);
  return bad == 0;
}

// VPP: the video processor copies (scales 1:1) the pattern into a new surface; GL reads it.
static bool t_vpp() {
  VASurfaceID src = make_surface(true), dst = make_surface(false);
  if (src == VA_INVALID_SURFACE || dst == VA_INVALID_SURFACE) return false;
  VAConfigID cfg; VAContextID ctx;
  if (vaCreateConfig(va, VAProfileNone, VAEntrypointVideoProc, nullptr, 0, &cfg)) { std::printf("  no VideoProc\n"); return false; }
  if (vaCreateContext(va, cfg, W, H, 0, &dst, 1, &ctx)) { std::printf("  vaCreateContext failed\n"); return false; }
  VAProcPipelineParameterBuffer pp{};
  pp.surface = src; pp.output_background_color = 0xff000000;
  VARectangle r{0, 0, W, H}; pp.surface_region = &r; pp.output_region = &r;
  VABufferID b;
  vaCreateBuffer(va, ctx, VAProcPipelineParameterBufferType, sizeof pp, 1, &pp, &b);
  VAStatus st;
  if ((st = vaBeginPicture(va, ctx, dst)) || (st = vaRenderPicture(va, ctx, &b, 1)) || (st = vaEndPicture(va, ctx))) {
    std::printf("  VPP submit %d\n", st); return false;
  }
  vaSyncSurface(va, dst);
  bool ok = check_planes(dst, expect_pattern, "vpp output");
  vaDestroyContext(va, ctx); vaDestroyConfig(va, cfg);
  vaDestroySurfaces(va, &src, 1); vaDestroySurfaces(va, &dst, 1);
  return ok;
}

int main(int argc, char **argv) {
  int fd = open("/dev/dri/renderD128", O_RDWR);
  if (fd < 0) { std::printf("RESULT no render node\n"); return 2; }
  va = vaGetDisplayDRM(fd);
  int vmaj, vmin;
  if (!va || vaInitialize(va, &vmaj, &vmin)) { std::printf("RESULT vaInitialize failed\n"); return 2; }
  std::printf("VA %d.%d %s\n", vmaj, vmin, vaQueryVendorString(va));

  void *egl = dlopen("libEGL.so.1", RTLD_NOW);
  if (!egl) { std::printf("RESULT no libEGL\n"); return 2; }
  auto gpa = (PFNEGLGETPROCADDRESSPROC)dlsym(egl, "eglGetProcAddress");
  auto getPlatformDisplay = (PFNEGLGETPLATFORMDISPLAYEXTPROC)gpa("eglGetPlatformDisplayEXT");
  auto eglInit = (PFNEGLINITIALIZEPROC)gpa("eglInitialize");
  auto eglBind = (PFNEGLBINDAPIPROC)gpa("eglBindAPI");
  auto eglCtx = (PFNEGLCREATECONTEXTPROC)gpa("eglCreateContext");
  auto eglCur = (PFNEGLMAKECURRENTPROC)gpa("eglMakeCurrent");
  auto eglQS = (PFNEGLQUERYSTRINGPROC)gpa("eglQueryString");
  eglCreateImageKHR = (PFNEGLCREATEIMAGEKHRPROC)gpa("eglCreateImageKHR");
  eglDestroyImageKHR = (PFNEGLDESTROYIMAGEKHRPROC)gpa("eglDestroyImageKHR");
  dpy = getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, nullptr, nullptr);
  EGLint maj, min;
  if (!dpy || !eglInit(dpy, &maj, &min)) { std::printf("RESULT no EGL display\n"); return 2; }
  std::string ex = eglQS(dpy, EGL_EXTENSIONS);
  have_modifiers = ex.find("EGL_EXT_image_dma_buf_import_modifiers") != std::string::npos;
  std::printf("EGL %d.%d dma_buf_import %d modifiers %d\n", maj, min,
              ex.find("EGL_EXT_image_dma_buf_import ") != std::string::npos, have_modifiers);
  eglBind(EGL_OPENGL_ES_API);
  EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCtx(dpy, nullptr, EGL_NO_CONTEXT, attr);
  if (!c || !eglCur(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { std::printf("RESULT no ES 3.2 context\n"); return 2; }
#define LOAD(T, n) n = (T)gpa(#n);
  GLF(LOAD)
  std::printf("GL %s | %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
  GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);

  struct T { const char *n; bool (*f)(); } ts[] = {{"planes", t_planes}, {"external", t_external}, {"vpp", t_vpp}};
  int run = 0, fail = 0;
  for (auto &t : ts) {
    bool want = argc < 2;
    for (int i = 1; i < argc; i++) want |= !std::strcmp(argv[i], t.n);
    if (!want) continue;
    run++;
    bool ok = t.f();
    for (GLenum ge; (ge = glGetError()) != GL_NO_ERROR;) { std::printf("  GL error 0x%x\n", ge); ok = false; }
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", t.n); std::fflush(stdout);
    fail += !ok;
  }
  std::printf("RESULT %d/%d passed\n", run - fail, run);
  return fail ? 1 : 0;
}

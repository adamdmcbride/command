// rtcost: V3D time of a compositor-like full-screen pass (one textured quad from a 1920x1080 RGBA8 window texture)
// into scanout-style render targets: gbm BO of FORMAT/MODIFIER imported as an EGLImage renderbuffer.
//   rtcost [FRAMES]   prints one line per target: V3D ms per frame (bin/render), and a pixel CRC of the result.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl31.h>
#include <GLES2/gl2ext.h>
#include <gbm.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <vector>
#include <string>
#include <zlib.h>

struct Q { double bin = 0, render = 0, csd = 0; };
static Q v3d() { Q r; FILE *f = fopen("/sys/devices/platform/axi/1002000000.gpu/gpu_stats", "r"); if (!f) return r; char l[256];
  while (fgets(l, sizeof l, f)) { char q[32]; unsigned long long ts, j, rt; if (sscanf(l, "%31s %llu %llu %llu", q, &ts, &j, &rt) == 4) {
    if (!strcmp(q, "bin")) r.bin += rt / 1e6; if (!strcmp(q, "render")) r.render += rt / 1e6; if (!strcmp(q, "csd")) r.csd += rt / 1e6; } } fclose(f); return r; }
#define DIE(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); exit(1); } while (0)

static GLuint prog(const char *vs, const char *fs) { auto sh = [](GLenum t, const char *s) { GLuint h = glCreateShader(t); glShaderSource(h, 1, &s, nullptr); glCompileShader(h);
  GLint ok; glGetShaderiv(h, GL_COMPILE_STATUS, &ok); if (!ok) { char b[1024]; glGetShaderInfoLog(h, 1024, nullptr, b); DIE("shader: %s", b); } return h; };
  GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, vs)); glAttachShader(p, sh(GL_FRAGMENT_SHADER, fs)); glLinkProgram(p); return p; }

int main(int argc, char **argv) {
  const int FR = argc > 1 ? atoi(argv[1]) : 120, W = getenv("RT_W") ? atoi(getenv("RT_W")) : 1920, H = getenv("RT_H") ? atoi(getenv("RT_H")) : 1080;
  int fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC); gbm_device *g = gbm_create_device(fd);
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_GBM_KHR, g, nullptr); if (!eglInitialize(d, nullptr, nullptr)) DIE("egl init");
  eglBindAPI(EGL_OPENGL_ES_API); EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) DIE("make current");
  printf("GL %s | %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
  auto img_rb = (PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC)eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
  // The "window": a 1920x1080 RGBA8 texture with a fixed pattern.
  std::vector<uint32_t> px(W * H); for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) px[y * W + x] = (x * 7 + y * 13) ^ (x << 8) ^ (y << 16) ^ 0xff000000u;
  GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  GLuint p = prog("#version 300 es\nout vec2 uv; void main(){ vec2 v = vec2(gl_VertexID & 1, gl_VertexID >> 1); uv = vec2(v.x, 1.0 - v.y); gl_Position = vec4(v * 2.0 - 1.0, 0, 1); }",
                  "#version 300 es\nprecision mediump float; in vec2 uv; uniform sampler2D t; out vec4 o; void main(){ o = texture(t, uv); }");
  glUseProgram(p);
  struct T { const char *name; uint32_t fourcc; uint64_t mod; } ts[] = {
    {"XR24-linear", DRM_FORMAT_XRGB8888, DRM_FORMAT_MOD_LINEAR}, {"XR24-uif", DRM_FORMAT_XRGB8888, DRM_FORMAT_MOD_BROADCOM_UIF},
    {"AR30-linear", DRM_FORMAT_ARGB2101010, DRM_FORMAT_MOD_LINEAR}, {"AR30-uif", DRM_FORMAT_ARGB2101010, DRM_FORMAT_MOD_BROADCOM_UIF},
    {"XR30-linear", DRM_FORMAT_XRGB2101010, DRM_FORMAT_MOD_LINEAR},
    {"AB4H-linear", DRM_FORMAT_ABGR16161616F, DRM_FORMAT_MOD_LINEAR}, {"AB4H-uif", DRM_FORMAT_ABGR16161616F, DRM_FORMAT_MOD_BROADCOM_UIF}};
  const char *only = getenv("RT_ONLY");
  // RT_COUNTERS=a,b,c: V3D performance counters (GL_AMD_performance_monitor) over the timed frames, per frame.
  auto gGroups = (PFNGLGETPERFMONITORGROUPSAMDPROC)eglGetProcAddress("glGetPerfMonitorGroupsAMD");
  auto gCounters = (PFNGLGETPERFMONITORCOUNTERSAMDPROC)eglGetProcAddress("glGetPerfMonitorCountersAMD");
  auto gCName = (PFNGLGETPERFMONITORCOUNTERSTRINGAMDPROC)eglGetProcAddress("glGetPerfMonitorCounterStringAMD");
  auto gGen = (PFNGLGENPERFMONITORSAMDPROC)eglGetProcAddress("glGenPerfMonitorsAMD");
  auto gSel = (PFNGLSELECTPERFMONITORCOUNTERSAMDPROC)eglGetProcAddress("glSelectPerfMonitorCountersAMD");
  auto gBegin = (PFNGLBEGINPERFMONITORAMDPROC)eglGetProcAddress("glBeginPerfMonitorAMD");
  auto gEnd = (PFNGLENDPERFMONITORAMDPROC)eglGetProcAddress("glEndPerfMonitorAMD");
  auto gData = (PFNGLGETPERFMONITORCOUNTERDATAAMDPROC)eglGetProcAddress("glGetPerfMonitorCounterDataAMD");
  std::vector<GLuint> cids; std::vector<std::string> cnames; GLuint grp = 0;
  if (const char *want = getenv("RT_COUNTERS")) { GLint ng; GLuint gs[8]; gGroups(&ng, 8, gs); grp = gs[0];
    GLint nc, maxa; std::vector<GLuint> cs(256); gCounters(grp, &nc, &maxa, 256, cs.data()); std::string w = std::string(",") + want + ",";
    for (int i = 0; i < nc; i++) { char nm[128]; GLsizei l; gCName(grp, cs[i], 128, &l, nm); if (!strcmp(want, "list")) printf("COUNTER %s\n", nm);
      else if (w.find("," + std::string(nm) + ",") != std::string::npos) { cids.push_back(cs[i]); cnames.push_back(nm); } }
    if (!strcmp(want, "list")) return 0; }
  for (int rep = 0; rep < (getenv("RT_REPS") ? atoi(getenv("RT_REPS")) : 3); rep++)
  for (auto &t : ts) { if (only && !strstr(only, t.name)) continue;
    gbm_bo *bo = gbm_bo_create_with_modifiers2(g, W, H, t.fourcc, &t.mod, 1, GBM_BO_USE_RENDERING);
    if (!bo) { printf("RT %s unavailable (gbm)\n", t.name); continue; }
    int bfd = gbm_bo_get_fd(bo); uint64_t m = gbm_bo_get_modifier(bo);
    EGLAttrib a[] = {EGL_WIDTH, W, EGL_HEIGHT, H, EGL_LINUX_DRM_FOURCC_EXT, (EGLAttrib)t.fourcc, EGL_DMA_BUF_PLANE0_FD_EXT, bfd,
      EGL_DMA_BUF_PLANE0_OFFSET_EXT, (EGLAttrib)gbm_bo_get_offset(bo, 0), EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLAttrib)gbm_bo_get_stride(bo),
      EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, (EGLAttrib)(m & 0xffffffff), EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, (EGLAttrib)(m >> 32), EGL_NONE};
    EGLImage img = eglCreateImage(d, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, a);
    if (img == EGL_NO_IMAGE) { printf("RT %s unavailable (import 0x%x)\n", t.name, eglGetError()); close(bfd); gbm_bo_destroy(bo); continue; }
    GLuint rb, fb; glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb); img_rb(GL_RENDERBUFFER, img);
    glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { printf("RT %s incomplete\n", t.name); continue; }
    glViewport(0, 0, W, H); for (int i = 0; i < 5; i++) { glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); glFinish(); }
    GLuint mon = 0; if (!cids.empty()) { gGen(1, &mon); gSel(mon, GL_TRUE, grp, cids.size(), cids.data()); gBegin(mon); }
    Q a0 = v3d();
    for (int i = 0; i < FR; i++) { glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); glFinish(); }
    Q a1 = v3d();
    if (mon) { gEnd(mon); std::vector<GLuint> dv(cids.size() * 4 + 4); GLsizei wr = 0; gData(mon, GL_PERFMON_RESULT_AMD, dv.size() * 4, dv.data(), &wr);
      printf("CTR %-12s", t.name); for (int i = 0; i + 3 < wr / 4; ) { GLuint g2 = dv[i], c2 = dv[i + 1]; uint64_t v; memcpy(&v, &dv[i + 2], 8); i += 4;
        for (size_t j = 0; j < cids.size(); j++) if (cids[j] == c2 && g2 == grp) printf(" %s=%llu", cnames[j].c_str(), (unsigned long long)(v / FR)); } printf("\n"); }
    std::vector<uint8_t> rd(W * H * 4); glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, rd.data());
    printf("RT %-12s mod=0x%016llx stride=%u V3D %.3f ms per frame (bin %.3f render %.3f) crc=%08lx\n", t.name, (unsigned long long)m, gbm_bo_get_stride(bo),
           (a1.bin - a0.bin + a1.render - a0.render) / FR, (a1.bin - a0.bin) / FR, (a1.render - a0.render) / FR, crc32(0, rd.data(), rd.size()));
    glDeleteFramebuffers(1, &fb); glDeleteRenderbuffers(1, &rb); eglDestroyImage(d, img); close(bfd); gbm_bo_destroy(bo);
  }
  // RT_COPY=1: the two-step path. Render the quad into a UIF RGBA8 texture, then a compute pass copies it to a linear
  // buffer with 16-byte (4 pixel) writes per invocation. Timed separately: render (bin+render) and copy (csd).
  if (getenv("RT_COPY")) {
    GLuint ct; glGenTextures(1, &ct); glBindTexture(GL_TEXTURE_2D, ct); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
    GLuint fb; glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ct, 0);
    GLuint sb; glGenBuffers(1, &sb); glBindBuffer(GL_SHADER_STORAGE_BUFFER, sb); glBufferData(GL_SHADER_STORAGE_BUFFER, W * H * 4, nullptr, GL_STATIC_DRAW);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, sb);
    for (int lx : {16, 32, 64}) for (int px : {1, 4}) {
      char src[1024]; snprintf(src, sizeof src, "#version 310 es\nlayout(local_size_x = %d) in; layout(binding = 0, rgba8) readonly uniform highp image2D s;\n"
        "layout(std430, binding = 0) writeonly buffer O { %s o[]; }; uniform int W;\n"
        "void main(){ int i = int(gl_GlobalInvocationID.x); int x = (i %% (W / %d)) * %d, y = i / (W / %d);\n"
        "%s }", lx, px == 4 ? "uvec4" : "uint", px, px, px,
        px == 4 ? "o[i] = uvec4(packUnorm4x8(imageLoad(s, ivec2(x, y))), packUnorm4x8(imageLoad(s, ivec2(x + 1, y))), packUnorm4x8(imageLoad(s, ivec2(x + 2, y))), packUnorm4x8(imageLoad(s, ivec2(x + 3, y))));"
                : "o[i] = packUnorm4x8(imageLoad(s, ivec2(x, y)));");
      GLuint cs = glCreateShader(GL_COMPUTE_SHADER); const char *cp = src; glShaderSource(cs, 1, &cp, nullptr); glCompileShader(cs);
      GLint ok; glGetShaderiv(cs, GL_COMPILE_STATUS, &ok); if (!ok) { char b[1024]; glGetShaderInfoLog(cs, 1024, nullptr, b); DIE("cs: %s", b); }
      GLuint cpg = glCreateProgram(); glAttachShader(cpg, cs); glLinkProgram(cpg);
      glBindImageTexture(0, ct, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA8);
      const int groups = W * H / px / lx;
      auto frame = [&](bool copy) { glUseProgram(p); glBindFramebuffer(GL_FRAMEBUFFER, fb); glBindTexture(GL_TEXTURE_2D, tex); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        if (copy) { glUseProgram(cpg); glUniform1i(glGetUniformLocation(cpg, "W"), W); glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT); glDispatchCompute(groups, 1, 1); }
        glFinish(); };
      for (int i = 0; i < 5; i++) frame(true);
      Q a0 = v3d(); for (int i = 0; i < FR; i++) frame(true); Q a1 = v3d();
      std::vector<uint8_t> rd(W * H * 4); glBindBuffer(GL_SHADER_STORAGE_BUFFER, sb);
      void *mp = glMapBufferRange(GL_SHADER_STORAGE_BUFFER, 0, W * H * 4, GL_MAP_READ_BIT); memcpy(rd.data(), mp, rd.size()); glUnmapBuffer(GL_SHADER_STORAGE_BUFFER);
      printf("COPY uif-render+cs lx=%d px=%d render %.3f ms (bin %.3f) copy %.3f ms total %.3f ms crc=%08lx\n", lx, px, (a1.render - a0.render) / FR, (a1.bin - a0.bin) / FR,
             (a1.csd - a0.csd) / FR, (a1.bin - a0.bin + a1.render - a0.render + a1.csd - a0.csd) / FR, crc32(0, rd.data(), rd.size()));
    }
  }
  return 0;
}

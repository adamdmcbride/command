// rtcost: V3D time of a compositor-like full-screen pass (one textured quad from a 1920x1080 RGBA8 window texture)
// into scanout-style render targets: gbm BO of FORMAT/MODIFIER imported as an EGLImage renderbuffer.
//   rtcost [FRAMES]   prints one line per target: V3D ms per frame (bin/render), and a pixel CRC of the result.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl31.h>
#include <GLES2/gl2ext.h>
#ifndef RT_COPY_CHECK
#include <gbm.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <unistd.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <vector>
#include <string>
#include <zlib.h>

struct Q { double bin = 0, render = 0, csd = 0; };
#ifdef RT_COPY_CHECK
static Q v3d() { return {}; } // The software reference has no Pi counters.
#else
static Q v3d() { Q r; FILE *f = fopen("/sys/devices/platform/axi/1002000000.gpu/gpu_stats", "r"); if (!f) return r; char l[256];
  while (fgets(l, sizeof l, f)) { char q[32]; unsigned long long ts, j, rt; if (sscanf(l, "%31s %llu %llu %llu", q, &ts, &j, &rt) == 4) {
    if (!strcmp(q, "bin")) r.bin += rt / 1e6; if (!strcmp(q, "render")) r.render += rt / 1e6; if (!strcmp(q, "csd")) r.csd += rt / 1e6; } } fclose(f); return r; }
#endif
#define DIE(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); exit(1); } while (0)

static GLuint prog(const char *vs, const char *fs) { auto sh = [](GLenum t, const char *s) { GLuint h = glCreateShader(t); glShaderSource(h, 1, &s, nullptr); glCompileShader(h);
  GLint ok; glGetShaderiv(h, GL_COMPILE_STATUS, &ok); if (!ok) { char b[1024]; glGetShaderInfoLog(h, 1024, nullptr, b); DIE("shader: %s", b); } return h; };
  GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, vs)); glAttachShader(p, sh(GL_FRAGMENT_SHADER, fs)); glLinkProgram(p);
  GLint linked = 0; glGetProgramiv(p, GL_LINK_STATUS, &linked);
  if (!linked) DIE("raster link failed");
  return p; }

int main(int argc, char **argv) {
  const int FR = argc > 1 ? atoi(argv[1]) : 120, W = getenv("RT_W") ? atoi(getenv("RT_W")) : 1920, H = getenv("RT_H") ? atoi(getenv("RT_H")) : 1080;
  if (FR < 1 || W < 1 || H < 1 || W > 16384 || H > 16384) DIE("invalid dimensions or frame count");
#ifdef RT_COPY_CHECK
  EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  if (!d || !eglInitialize(d, nullptr, nullptr) || !getenv("RT_COPY")) DIE("software EGL or RT_COPY missing");
#else
  int fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC); gbm_device *g = gbm_create_device(fd);
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_GBM_KHR, g, nullptr); if (!eglInitialize(d, nullptr, nullptr)) DIE("egl init");
#endif
  eglBindAPI(EGL_OPENGL_ES_API); EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) DIE("make current");
  printf("GL %s | %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
#ifdef RT_COPY_CHECK
  if (!strstr(reinterpret_cast<const char *>(glGetString(GL_RENDERER)), "llvmpipe")) DIE("expected llvmpipe");
#else
  auto img_rb = (PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC)eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
#endif
  // The "window": a 1920x1080 RGBA8 texture with a fixed pattern.
  std::vector<uint32_t> px(W * H); for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) px[y * W + x] = (x * 7 + y * 13) ^ (x << 8) ^ (y << 16) ^ 0xff000000u;
  GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  GLuint p = prog("#version 300 es\nout vec2 uv; void main(){ vec2 v = vec2(gl_VertexID & 1, gl_VertexID >> 1); uv = vec2(v.x, 1.0 - v.y); gl_Position = vec4(v * 2.0 - 1.0, 0, 1); }",
                  "#version 300 es\nprecision mediump float; in vec2 uv; uniform sampler2D t; out vec4 o; void main(){ o = texture(t, uv); }");
  glUseProgram(p);
#ifndef RT_COPY_CHECK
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
#endif
  // Render to RGBA8, then copy rows to a tightly packed SSBO. Compare with
  // the actual RGBA8 source, independent of the scanout format and stride.
  if (getenv("RT_COPY")) {
    if (glGetError() != GL_NO_ERROR) DIE("error before copy setup");
    const size_t bytes = size_t(W) * H * 4;
    GLint maxX = 0, maxY = 0, maxBlock = 0;
    glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 0, &maxX);
    glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 1, &maxY);
    glGetIntegerv(GL_MAX_SHADER_STORAGE_BLOCK_SIZE, &maxBlock);
    if (maxX <= 0 || H > maxY || maxBlock <= 0 || bytes + 64 > size_t(maxBlock))
      DIE("copy exceeds dispatch or buffer limit");
    GLuint ct, fb, sb;
    glGenTextures(1, &ct);
    glBindTexture(GL_TEXTURE_2D, ct);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
    glGenFramebuffers(1, &fb);
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ct, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) DIE("copy framebuffer");
    glViewport(0, 0, W, H);
    glBindTexture(GL_TEXTURE_2D, tex);
    glGenBuffers(1, &sb);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, sb);
    glBindImageTexture(0, ct, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA8);
    std::vector<uint8_t> raster(bytes), poison(bytes + 64, 0xa5);
    for (int lx : {16, 32, 64}) for (int lanes : {1, 4}) {
      const int groups = (W + lx * lanes - 1) / (lx * lanes);
      if (groups > maxX) DIE("too many X workgroups");
      const bool packed = lanes == 4 && W % 4 == 0;
      const std::string src = "#version 310 es\nlayout(local_size_x=" + std::to_string(lx) +
          ") in;\n#define LANES " + std::to_string(lanes) +
          (packed ? "\n#define PACKED\n" : "\n") + R"(
layout(binding=0, rgba8) readonly uniform highp image2D s;
layout(std430, binding=0) writeonly buffer O {
#ifdef PACKED
    uvec4 o[];
#else
    uint o[];
#endif
};
void main() {
    ivec2 size = imageSize(s);
    int x = int(gl_GlobalInvocationID.x) * LANES;
    int y = int(gl_GlobalInvocationID.y);
    if (x >= size.x) return;
    int i = y * size.x + x;
#ifdef PACKED
    o[i >> 2] = uvec4(packUnorm4x8(imageLoad(s, ivec2(x, y))),
                      packUnorm4x8(imageLoad(s, ivec2(x+1, y))),
                      packUnorm4x8(imageLoad(s, ivec2(x+2, y))),
                      packUnorm4x8(imageLoad(s, ivec2(x+3, y))));
#else
    for (int j=0; j<LANES && x+j<size.x; ++j)
        o[i+j] = packUnorm4x8(imageLoad(s, ivec2(x+j, y)));
#endif
})";
      GLuint cs = glCreateShader(GL_COMPUTE_SHADER);
      const char *cp = src.c_str();
      glShaderSource(cs, 1, &cp, nullptr);
      glCompileShader(cs);
      GLint ok = 0;
      glGetShaderiv(cs, GL_COMPILE_STATUS, &ok);
      if (!ok) { char b[1024]; glGetShaderInfoLog(cs, sizeof b, nullptr, b); DIE("cs: %s", b); }
      GLuint cpg = glCreateProgram();
      glAttachShader(cpg, cs);
      glLinkProgram(cpg);
      glGetProgramiv(cpg, GL_LINK_STATUS, &ok);
      if (!ok) DIE("compute link failed");
      glBufferData(GL_SHADER_STORAGE_BUFFER, poison.size(), poison.data(), GL_DYNAMIC_COPY);
      glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, sb);
      auto frame = [&]() {
        glUseProgram(p);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glUseProgram(cpg);
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
        glDispatchCompute(groups, H, 1);
        glFinish();
      };
      for (int i = 0; i < 5; ++i) frame();
      if (glGetError() != GL_NO_ERROR) DIE("warmup failed");
      // A successful warmup must not hide a missing timed write.
      glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
      glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, poison.size(), poison.data());
      glFinish();
      [[maybe_unused]] Q a0 = v3d();
      for (int i = 0; i < FR; ++i) frame();
      [[maybe_unused]] Q a1 = v3d();
      glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
      glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, raster.data());
      const auto *out = static_cast<const uint8_t *>(
          glMapBufferRange(GL_SHADER_STORAGE_BUFFER, 0, poison.size(), GL_MAP_READ_BIT));
      if (!out || glGetError() != GL_NO_ERROR) DIE("copy readback failed");
      if (memcmp(out, raster.data(), bytes)) {
        size_t i = 0;
        while (i < bytes && out[i] == raster[i]) ++i;
        if (i == bytes) DIE("unstable copy readback");
        DIE("copy mismatch lx=%d px=%d byte=%zu got=%u expected=%u", lx, lanes, i, out[i], raster[i]);
      }
      if (memcmp(out + bytes, poison.data() + bytes, 64)) DIE("copy overwrote guard");
      if (!glUnmapBuffer(GL_SHADER_STORAGE_BUFFER)) DIE("copy buffer invalidated");
#ifdef RT_COPY_CHECK
      printf("REF %dx%d lx=%d px=%d bytes=%zu guard=64 groups=%dx%d crc=%08lx old_x=%d limit=%d\n",
             W, H, lx, lanes, bytes, groups, H, crc32(0, raster.data(), raster.size()),
             W * H / lanes / lx, maxX);
#else
      printf("COPY uif-render+cs lx=%d px=%d render %.3f ms (bin %.3f) copy %.3f ms total %.3f ms crc=%08lx verified=%zu guard=64 groups=%dx%d\n",
             lx, lanes, (a1.render - a0.render) / FR, (a1.bin - a0.bin) / FR,
             (a1.csd - a0.csd) / FR, (a1.bin - a0.bin + a1.render - a0.render + a1.csd - a0.csd) / FR,
             crc32(0, raster.data(), raster.size()), bytes, groups, H);
#endif
      glUseProgram(0);
      glDeleteShader(cs);
      glDeleteProgram(cpg);
    }
    glDeleteBuffers(1, &sb);
    glDeleteFramebuffers(1, &fb);
    glDeleteTextures(1, &ct);
  }
  return 0;
}

// SPDX-License-Identifier: MIT
// p030gl: can a GL client import a real decoder frame (P030 SAND128, two planes) as ONE EGLImage and sample it
// through samplerExternalOES, as kwin's 0002-p030-yuv-import.patch does? No compositor involved.
//   1. VA-API decodes FILE (HEVC Main10 on rpi-hevc-dec) and exports frame N (P030 / SAND128 dmabufs).
//   2. eglCreateImage(EGL_LINUX_DMA_BUF_EXT) with both planes and the SAND128 modifier, then a full-screen draw
//      through samplerExternalOES into an RGB10_A2 FBO, read back.
//   3. The same frame decoded in software (yuv420p10le) is converted to RGB with every matrix/range pair; the
//      best fit names the conversion Mesa used, and the max/mean error against it is printed (in 10-bit codes).
//   4. Imports + draws FRAMES frames and prints the V3D time per frame (sysfs gpu_stats).
// DRAWS=n full-screen draws per imported frame (default 1): the per-draw and per-import V3D cost separate.
// HINT=default|709|2020|601 and RANGE=narrow|full set EGL_YUV_COLOR_SPACE_HINT_EXT / EGL_SAMPLE_RANGE_HINT_EXT.
// Usage: p030gl FILE [N=30] [FRAMES=60]. Run under one-probe.sh for a private Mesa kit, or plain for the system one.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <drm_fourcc.h>
#include <va/va.h>
#include <va/va_drmcommon.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vaapi.h>
}
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define DIE(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); printf("RESULT p030gl FAIL\n"); exit(2); } while (0)

// V3D busy time per queue (bin, render, tfu, csd, cache_clean, cpu) in ms, from sysfs gpu_stats.
struct Q { double ms[6] = {}; double sum() const { double s = 0; for (double m : ms) s += m; return s; } };
static Q v3d_ms() {
  Q r; FILE *f = fopen("/sys/devices/platform/axi/1002000000.gpu/gpu_stats", "r"); if (!f) return r;
  char line[256]; static const char *names[6] = {"bin", "render", "tfu", "csd", "cache_clean", "cpu"};
  while (fgets(line, sizeof line, f)) { char q[32]; unsigned long long ts, jobs, rt;
    if (sscanf(line, "%31s %llu %llu %llu", q, &ts, &jobs, &rt) == 4) for (int i = 0; i < 6; i++) if (!strcmp(q, names[i])) r.ms[i] += rt / 1e6; }
  fclose(f); return r; }

// Decodes FILE with hardware (want_hw) or software and calls fn(frame, index) for each frame until it returns false.
template <class F> static void decode(const char *file, bool want_hw, F fn) {
  AVFormatContext *fmt = nullptr; if (avformat_open_input(&fmt, file, nullptr, nullptr) < 0) DIE("open %s", file);
  avformat_find_stream_info(fmt, nullptr); const AVCodec *codec = nullptr;
  int si = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0); if (si < 0) DIE("no video");
  AVCodecContext *cc = avcodec_alloc_context3(codec); avcodec_parameters_to_context(cc, fmt->streams[si]->codecpar);
  AVBufferRef *hw = nullptr;
  if (want_hw) {
    if (av_hwdevice_ctx_create(&hw, AV_HWDEVICE_TYPE_VAAPI, "/dev/dri/renderD128", nullptr, 0) < 0) DIE("vaapi device");
    cc->hw_device_ctx = av_buffer_ref(hw);
    cc->get_format = [](AVCodecContext *, const enum AVPixelFormat *f) { for (; *f != AV_PIX_FMT_NONE; f++) if (*f == AV_PIX_FMT_VAAPI) return *f; return AV_PIX_FMT_NONE; };
    cc->extra_hw_frames = 4; }
  if (avcodec_open2(cc, codec, nullptr) < 0) DIE("codec open");
  AVPacket *pkt = av_packet_alloc(); AVFrame *f = av_frame_alloc(); int n = 0; bool go = true, eof = false;
  while (go) {
    int r = avcodec_receive_frame(cc, f);
    if (r == AVERROR(EAGAIN)) { if (eof) break;
      if (av_read_frame(fmt, pkt) < 0) { avcodec_send_packet(cc, nullptr); eof = true; continue; }
      if (pkt->stream_index == si) avcodec_send_packet(cc, pkt); av_packet_unref(pkt); continue; }
    if (r < 0) break;
    go = fn(f, n++, hw); av_frame_unref(f); }
  av_frame_free(&f); av_packet_free(&pkt); avcodec_free_context(&cc); avformat_close_input(&fmt); if (hw) av_buffer_unref(&hw); }

static const char *vs = "#version 300 es\nout vec2 uv; void main(){ vec2 p = vec2(gl_VertexID & 1, gl_VertexID >> 1); uv = p; gl_Position = vec4(p * 2.0 - 1.0, 0, 1); }\n";
static const char *fs = "#version 300 es\n#extension GL_OES_EGL_image_external_essl3 : require\nprecision highp float; uniform samplerExternalOES t; in vec2 uv; out vec4 c; void main(){ c = texture(t, uv); }\n";
static GLuint shader(GLenum k, const char *src) { GLuint s = glCreateShader(k); glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
  GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); if (!ok) { char log[2048]; glGetShaderInfoLog(s, sizeof log, nullptr, log); DIE("shader: %s", log); } return s; }

int main(int argc, char **argv) {
  if (argc < 2) DIE("usage: p030gl FILE [N] [FRAMES]");
  const char *file = argv[1]; const int N = argc > 2 ? atoi(argv[2]) : 30, FRAMES = argc > 3 ? atoi(argv[3]) : 60;
  std::string hint = getenv("HINT") ? getenv("HINT") : "default", range = getenv("RANGE") ? getenv("RANGE") : "default";

  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  if (!eglInitialize(dpy, nullptr, nullptr)) DIE("eglInitialize 0x%x", eglGetError());
  eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
  if (!ctx || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) DIE("context 0x%x", eglGetError());
  printf("GL %s | %s | %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER), eglQueryString(dpy, EGL_VENDOR));
  auto create_image = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
  auto destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
  auto target = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");

  GLuint prog = glCreateProgram(); glAttachShader(prog, shader(GL_VERTEX_SHADER, vs)); glAttachShader(prog, shader(GL_FRAGMENT_SHADER, fs));
  glLinkProgram(prog); glUseProgram(prog); GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
  GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_EXTERNAL_OES, tex);
  glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

  int W = 0, H = 0; std::vector<uint32_t> got; GLuint fbo = 0, rb = 0;
  const int DRAWS = getenv("DRAWS") ? atoi(getenv("DRAWS")) : 1;
  double wall = 0; Q gpu; int timed = 0; uint32_t fourcc = 0; uint64_t mod = 0; int imports_failed = 0;
  decode(file, true, [&](AVFrame *f, int i, AVBufferRef *hw) {
    VADisplay va = ((AVVAAPIDeviceContext *)((AVHWDeviceContext *)hw->data)->hwctx)->display;
    VASurfaceID s = (VASurfaceID)(uintptr_t)f->data[3]; vaSyncSurface(va, s);
    VADRMPRIMESurfaceDescriptor d;
    if (vaExportSurfaceHandle(va, s, VA_SURFACE_ATTRIB_MEM_TYPE_DRM_PRIME_2, VA_EXPORT_SURFACE_READ_ONLY | VA_EXPORT_SURFACE_COMPOSED_LAYERS, &d)) DIE("export");
    if (!W) { W = f->width; H = f->height; fourcc = d.layers[0].drm_format; mod = d.objects[d.layers[0].object_index[0]].drm_format_modifier;
      printf("FRAME %dx%d fourcc=%.4s planes=%u mod=0x%016llx", W, H, (const char *)&fourcc, d.layers[0].num_planes, (unsigned long long)mod);
      for (unsigned p = 0; p < d.layers[0].num_planes; p++) printf(" | p%u obj=%u off=%u pitch=%u", p, d.layers[0].object_index[p], d.layers[0].offset[p], d.layers[0].pitch[p]);
      printf(" | hint=%s range=%s\n", hint.c_str(), range.c_str());
      glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGB10_A2, W, H);
      glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
      if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) DIE("fbo"); glViewport(0, 0, W, H); }
    auto t0 = std::chrono::steady_clock::now(); Q g0 = v3d_ms();
    std::vector<EGLint> a = {EGL_WIDTH, W, EGL_HEIGHT, H, EGL_LINUX_DRM_FOURCC_EXT, (EGLint)d.layers[0].drm_format};
    static const EGLint key[2][5] = {{EGL_DMA_BUF_PLANE0_FD_EXT, EGL_DMA_BUF_PLANE0_OFFSET_EXT, EGL_DMA_BUF_PLANE0_PITCH_EXT, EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT},
                                     {EGL_DMA_BUF_PLANE1_FD_EXT, EGL_DMA_BUF_PLANE1_OFFSET_EXT, EGL_DMA_BUF_PLANE1_PITCH_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT}};
    for (unsigned p = 0; p < d.layers[0].num_planes && p < 2; p++) { unsigned o = d.layers[0].object_index[p]; uint64_t m = d.objects[o].drm_format_modifier;
      EGLint v[5] = {d.objects[o].fd, (EGLint)d.layers[0].offset[p], (EGLint)d.layers[0].pitch[p], (EGLint)(m & 0xffffffff), (EGLint)(m >> 32)};
      for (int k = 0; k < 5; k++) { a.push_back(key[p][k]); a.push_back(v[k]); } }
    if (hint != "default") { a.push_back(EGL_YUV_COLOR_SPACE_HINT_EXT); a.push_back(hint == "709" ? EGL_ITU_REC709_EXT : hint == "2020" ? EGL_ITU_REC2020_EXT : EGL_ITU_REC601_EXT); }
    if (range != "default") { a.push_back(EGL_SAMPLE_RANGE_HINT_EXT); a.push_back(range == "full" ? EGL_YUV_FULL_RANGE_EXT : EGL_YUV_NARROW_RANGE_EXT); }
    a.push_back(EGL_NONE);
    EGLImageKHR img = create_image(dpy, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, a.data());
    if (img == EGL_NO_IMAGE_KHR) { printf("IMPORT_FAILED frame=%d egl_error=0x%x\n", i, eglGetError()); imports_failed++;
      for (unsigned k = 0; k < d.num_objects; k++) close(d.objects[k].fd); return false; }
    target(GL_TEXTURE_EXTERNAL_OES, img);
    GLenum ge = glGetError(); if (ge) { printf("TARGET_FAILED frame=%d gl_error=0x%x\n", i, ge); imports_failed++; return false; }
    for (int k = 0; k < (i == N ? 1 : DRAWS); k++) glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (i == N) { got.resize((size_t)W * H); glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, got.data());
      ge = glGetError(); if (ge) DIE("readpixels 0x%x", ge); }
    glFinish();
    Q g1 = v3d_ms(); auto t1 = std::chrono::steady_clock::now();
    if (i > 2 && i != N) { for (int q = 0; q < 6; q++) gpu.ms[q] += g1.ms[q] - g0.ms[q]; wall += std::chrono::duration<double, std::milli>(t1 - t0).count(); timed++; }
    destroy_image(dpy, img); for (unsigned k = 0; k < d.num_objects; k++) close(d.objects[k].fd);
    return i + 1 < FRAMES; });
  if (imports_failed || got.empty()) { printf("RESULT p030gl FAIL import\n"); return 1; }
  printf("TIME %d frames, %d draws each: import+draws+finish %.2f ms wall, V3D %.2f ms per frame (bin %.2f render %.2f tfu %.2f csd %.2f cache %.2f cpu %.2f)\n",
         timed, DRAWS, wall / timed, gpu.sum() / timed, gpu.ms[0] / timed, gpu.ms[1] / timed, gpu.ms[2] / timed, gpu.ms[3] / timed, gpu.ms[4] / timed, gpu.ms[5] / timed);

  // Software reference for frame N (yuv420p10le, chroma sited left / MPEG-2 style, as HEVC default).
  std::vector<uint16_t> Y, U, V; int sw_w = 0, sw_h = 0;
  decode(file, false, [&](AVFrame *f, int i, AVBufferRef *) {
    if (i < N) return true;
    if (f->format != AV_PIX_FMT_YUV420P10LE) DIE("software format %d", f->format);
    sw_w = f->width; sw_h = f->height; Y.resize((size_t)sw_w * sw_h); U.resize((size_t)(sw_w / 2) * (sw_h / 2)); V.resize(U.size());
    for (int y = 0; y < sw_h; y++) memcpy(&Y[(size_t)y * sw_w], f->data[0] + (size_t)y * f->linesize[0], sw_w * 2);
    for (int y = 0; y < sw_h / 2; y++) { memcpy(&U[(size_t)y * (sw_w / 2)], f->data[1] + (size_t)y * f->linesize[1], sw_w); memcpy(&V[(size_t)y * (sw_w / 2)], f->data[2] + (size_t)y * f->linesize[2], sw_w); }
    return false; });
  if (sw_w != W || sw_h != H) DIE("software %dx%d vs %dx%d", sw_w, sw_h, W, H);

  // GL rows are bottom-up (draw maps uv.y=0 to the bottom row, which is texture row 0 = top of the image).
  // So FBO row r holds image row r; glReadPixels returns row 0 first. No flip needed.
  struct M { const char *name; double kr, kb; } mats[] = {{"BT.601", 0.299, 0.114}, {"BT.709", 0.2126, 0.0722}, {"BT.2020", 0.2627, 0.0593}};
  struct Fit { std::string name; double mean = 1e9, maxe = 0; int mx = 0, my = 0; } best;
  // Nearest chroma here; a filtered chroma costs a few codes on edges only. Sample a 1/16 grid for the fit.
  const bool bilinear = !getenv("NEAREST");
  auto chroma = [&](const std::vector<uint16_t> &P, int x, int y) -> double {
    const int cw = W / 2, ch = H / 2;
    if (!bilinear) return P[(size_t)(y / 2) * cw + x / 2];
    // GL_LINEAR on the half-size plane at the luma texel centre: u = (x + 0.5) / 2 - 0.5.
    double u = (x + 0.5) / 2 - 0.5, v = (y + 0.5) / 2 - 0.5; int x0 = (int)std::floor(u), y0 = (int)std::floor(v);
    double fx = u - x0, fy = v - y0; auto at = [&](int a, int b) { a = a < 0 ? 0 : a >= cw ? cw - 1 : a; b = b < 0 ? 0 : b >= ch ? ch - 1 : b; return (double)P[(size_t)b * cw + a]; };
    return (at(x0, y0) * (1 - fx) + at(x0 + 1, y0) * fx) * (1 - fy) + (at(x0, y0 + 1) * (1 - fx) + at(x0 + 1, y0 + 1) * fx) * fy; };
  auto rgb = [&](int x, int y, const M &m, bool full, double out[3]) {
    double yy = Y[(size_t)y * W + x], cb = chroma(U, x, y), cr = chroma(V, x, y);
    double Yn = full ? yy / 1023.0 : (yy - 64) / 876.0, Cb = full ? (cb - 512) / 1023.0 : (cb - 512) / 896.0, Cr = full ? (cr - 512) / 1023.0 : (cr - 512) / 896.0;
    double kg = 1 - m.kr - m.kb;
    double r = Yn + 2 * (1 - m.kr) * Cr, b = Yn + 2 * (1 - m.kb) * Cb, g = (Yn - m.kr * r - m.kb * b) / kg;
    out[0] = std::fmin(std::fmax(r, 0), 1) * 1023; out[1] = std::fmin(std::fmax(g, 0), 1) * 1023; out[2] = std::fmin(std::fmax(b, 0), 1) * 1023; };
  for (const M &m : mats) for (int full = 0; full < 2; full++) {
    double sum = 0, mx = 0; long n = 0; int ex = 0, ey = 0; std::vector<float> errs;
    for (int y = 0; y < H; y += 4) for (int x = 0; x < W; x += 4) {
      double ref[3]; rgb(x, y, m, full, ref); uint32_t p = got[(size_t)y * W + x];
      double g3[3] = {double(p & 1023), double((p >> 10) & 1023), double((p >> 20) & 1023)};
      for (int c = 0; c < 3; c++) { double e = std::fabs(g3[c] - ref[c]); errs.push_back((float)e); sum += e; if (e > mx) { mx = e; ex = x; ey = y; } } n += 3; }
    double mean = sum / n; std::sort(errs.begin(), errs.end());
    auto pct = [&](double q) { return errs[(size_t)(q * (errs.size() - 1))]; };
    printf("FIT %s %s: mean %.2f p99 %.1f p99.9 %.1f max %.0f (at %d,%d) [10-bit codes, %s chroma]\n", m.name, full ? "full" : "limited", mean,
           pct(0.99), pct(0.999), mx, ex, ey, bilinear ? "bilinear" : "nearest");
    if (mean < best.mean) best = {std::string(m.name) + (full ? " full" : " limited"), mean, mx, ex, ey}; }
  { // around the worst pixel of the best fit
    int x = best.mx, y = best.my; uint32_t p = got[(size_t)y * W + x];
    printf("WORST at %d,%d gl rgb=%u,%u,%u Y=%u Cb(n)=%u Cr(n)=%u; Y row:", x, y, p & 1023, (p >> 10) & 1023, (p >> 20) & 1023,
           Y[(size_t)y * W + x], U[(size_t)(y / 2) * (W / 2) + x / 2], V[(size_t)(y / 2) * (W / 2) + x / 2]);
    for (int k = -3; k <= 3; k++) if (x + k >= 0 && x + k < W) printf(" %u", Y[(size_t)y * W + x + k]);
    printf("; Cr row:"); for (int k = -2; k <= 2; k++) { int cx = x / 2 + k; if (cx >= 0 && cx < W / 2) printf(" %u", V[(size_t)(y / 2) * (W / 2) + cx]); }
    printf("\n"); }
  uint32_t c = got[(size_t)(H / 2) * W + W / 2];
  printf("CENTRE pixel gl rgb=%u,%u,%u yuv=%u,%u,%u\n", c & 1023, (c >> 10) & 1023, (c >> 20) & 1023,
         Y[(size_t)(H / 2) * W + W / 2], U[(size_t)(H / 4) * (W / 2) + W / 4], V[(size_t)(H / 4) * (W / 2) + W / 4]);
  // Pass: the best fit's mean is within 2 codes (chroma filtering and 8-bit-or-better internal precision).
  bool pass = best.mean < 2.0;
  printf("BEST %s mean %.2f max %.0f at %d,%d\n", best.name.c_str(), best.mean, best.maxe, best.mx, best.my);
  printf("RESULT p030gl %s fourcc=%.4s best=\"%s\"\n", pass ? "PASS" : "FAIL colour", (const char *)&fourcc, best.name.c_str());
  return pass ? 0 : 1;
}

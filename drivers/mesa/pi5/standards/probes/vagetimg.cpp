// SPDX-License-Identifier: MIT
// vagetimg: time vaGetImage itself and prove it bit-exact, with few frames in flight (CMA-friendly).
// Decodes FILE through VA-API (2 extra surfaces), calls vaGetImage into one NV12/P010 VAImage per frame,
// and hashes every frame (FNV-1a over the visible rows of both planes). Then decodes the same frames in
// software, converts them to NV12/P010 the same way (P010 = sample << 6) and compares hashes.
// The driver's mode comes from its environment: V4L2R_SAND_CPU=1 (CPU detile), V4L2R_TFU_COPY=1 (TFU + copy),
// neither (TFU in place when the image is udmabuf-backed).
// Usage: vagetimg FILE [frames=60]. Prints per-frame GetImage ms (mean/max) and RESULT.
#include <va/va.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
#include <libavutil/hwcontext_vaapi.h>
}
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define DIE(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); printf("RESULT vagetimg FAIL\n"); exit(2); } while (0)

static uint64_t fnv(uint64_t h, const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 1099511628211ull; } return h; }

template <class F> static void decode(const char *file, bool hw_on, int extra, F fn) {
  AVFormatContext *fmt = nullptr; if (avformat_open_input(&fmt, file, nullptr, nullptr) < 0) DIE("open %s", file);
  avformat_find_stream_info(fmt, nullptr); const AVCodec *codec = nullptr;
  int si = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0); if (si < 0) DIE("no video");
  AVCodecContext *cc = avcodec_alloc_context3(codec); avcodec_parameters_to_context(cc, fmt->streams[si]->codecpar);
  AVBufferRef *hw = nullptr;
  if (hw_on) {
    if (av_hwdevice_ctx_create(&hw, AV_HWDEVICE_TYPE_VAAPI, "/dev/dri/renderD128", nullptr, 0) < 0) DIE("vaapi device");
    cc->hw_device_ctx = av_buffer_ref(hw);
    cc->get_format = [](AVCodecContext *, const enum AVPixelFormat *f) { for (; *f != AV_PIX_FMT_NONE; f++) if (*f == AV_PIX_FMT_VAAPI) return *f; return AV_PIX_FMT_NONE; };
    cc->extra_hw_frames = extra; }
  else cc->thread_count = 4;
  if (avcodec_open2(cc, codec, nullptr) < 0) DIE("codec open");
  AVPacket *pkt = av_packet_alloc(); AVFrame *f = av_frame_alloc(); int n = 0; bool go = true, eof = false;
  while (go) {
    int r = avcodec_receive_frame(cc, f);
    if (r == AVERROR(EAGAIN)) { if (eof) break;
      if (av_read_frame(fmt, pkt) < 0) { avcodec_send_packet(cc, nullptr); eof = true; continue; }
      if (pkt->stream_index == si) avcodec_send_packet(cc, pkt); av_packet_unref(pkt); continue; }
    if (r < 0) DIE("decode error %d at frame %d", r, n);
    go = fn(f, n++, hw); av_frame_unref(f); }
  av_frame_free(&f); av_packet_free(&pkt); avcodec_free_context(&cc); avformat_close_input(&fmt); if (hw) av_buffer_unref(&hw); }

int main(int argc, char **argv) {
  if (argc < 2) DIE("usage: vagetimg FILE [frames]");
  const char *file = argv[1]; const int frames = argc > 2 ? atoi(argv[2]) : 60;
  std::vector<uint64_t> hw_hash, sw_hash; std::vector<double> ms;
  VAImage img{}; bool have_img = false; bool ten = false; int W = 0, H = 0;
  decode(file, true, 2, [&](AVFrame *f, int i, AVBufferRef *hw) {
    VADisplay va = ((AVVAAPIDeviceContext *)((AVHWDeviceContext *)hw->data)->hwctx)->display;
    VASurfaceID s = (VASurfaceID)(uintptr_t)f->data[3]; vaSyncSurface(va, s);
    if (!have_img) {
      W = f->width; H = f->height; ten = av_pix_fmt_desc_get(((AVHWFramesContext *)f->hw_frames_ctx->data)->sw_format)->comp[0].depth > 8;
      VAImageFormat vf{}; vf.fourcc = ten ? VA_FOURCC_P010 : VA_FOURCC_NV12; vf.byte_order = VA_LSB_FIRST; vf.bits_per_pixel = ten ? 24 : 12;
      if (vaCreateImage(va, &vf, W, H, &img) != VA_STATUS_SUCCESS) DIE("vaCreateImage");
      have_img = true;
      printf("IMAGE %.4s %dx%d pitch %u %u offsets %u %u size %u\n", (const char *)&vf.fourcc, W, H, img.pitches[0], img.pitches[1], img.offsets[0], img.offsets[1], img.data_size); }
    auto t0 = std::chrono::steady_clock::now();
    VAStatus st = vaGetImage(va, s, 0, 0, W, H, img.image_id);
    auto t1 = std::chrono::steady_clock::now();
    if (st != VA_STATUS_SUCCESS) DIE("vaGetImage %d at frame %d", st, i);
    ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
    void *p = nullptr; if (vaMapBuffer(va, img.buf, &p) != VA_STATUS_SUCCESS) DIE("vaMapBuffer");
    const uint8_t *b = (const uint8_t *)p; const size_t row = (size_t)W * (ten ? 2 : 1); uint64_t h = 1469598103934665603ull;
    for (int y = 0; y < H; y++) h = fnv(h, b + img.offsets[0] + (size_t)y * img.pitches[0], row);
    for (int y = 0; y < (H + 1) / 2; y++) h = fnv(h, b + img.offsets[1] + (size_t)y * img.pitches[1], row);
    vaUnmapBuffer(va, img.buf); hw_hash.push_back(h);
    if (i + 1 == frames) vaDestroyImage(va, img.image_id);
    return i + 1 < frames; });
  decode(file, false, 0, [&](AVFrame *f, int i, AVBufferRef *) {
    const int cw = (W + 1) / 2; std::vector<uint8_t> row((size_t)W * (ten ? 2 : 1)); uint64_t h = 1469598103934665603ull;
    for (int y = 0; y < H; y++) {
      if (ten) { const uint16_t *s = (const uint16_t *)(f->data[0] + (size_t)y * f->linesize[0]); uint16_t *d = (uint16_t *)row.data(); for (int x = 0; x < W; x++) d[x] = s[x] << 6; }
      else memcpy(row.data(), f->data[0] + (size_t)y * f->linesize[0], W);
      h = fnv(h, row.data(), row.size()); }
    for (int y = 0; y < (H + 1) / 2; y++) {
      for (int x = 0; x < cw; x++) {
        if (ten) { uint16_t *d = (uint16_t *)row.data(); d[2 * x] = ((const uint16_t *)(f->data[1] + (size_t)y * f->linesize[1]))[x] << 6; d[2 * x + 1] = ((const uint16_t *)(f->data[2] + (size_t)y * f->linesize[2]))[x] << 6; }
        else { row[2 * x] = f->data[1][(size_t)y * f->linesize[1] + x]; row[2 * x + 1] = f->data[2][(size_t)y * f->linesize[2] + x]; } }
      h = fnv(h, row.data(), row.size()); }
    sw_hash.push_back(h); return i + 1 < (int)hw_hash.size(); });
  int bad = 0, first = -1;
  for (size_t i = 0; i < hw_hash.size(); i++) if (i >= sw_hash.size() || hw_hash[i] != sw_hash[i]) { if (first < 0) first = (int)i; bad++; }
  double sum = 0, mx = 0; for (size_t i = 2; i < ms.size(); i++) { sum += ms[i]; if (ms[i] > mx) mx = ms[i]; }
  const char *mode = getenv("V4L2R_SAND_CPU") ? "cpu" : getenv("V4L2R_TFU_COPY") ? "tfu+copy" : "tfu-in-place";
  printf("GETIMAGE mode=%s %dx%d %s frames=%zu ms mean %.2f max %.2f (from frame 2) mismatched=%d first=%d\n", mode, W, H, ten ? "P010" : "NV12",
         hw_hash.size(), sum / (ms.size() - 2), mx, bad, first);
  printf("RESULT vagetimg %s\n", bad ? "FAIL" : "PASS");
  return bad ? 1 : 0;
}

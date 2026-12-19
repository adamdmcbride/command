// h264gpu: H.264 test decoder. FFmpeg's h264 decoder (patched, see
// patches/0001-h264gpu-hooks.patch) does the entropy decoding on the CPU;
// all reconstruction runs in Vulkan compute shaders (h264vk).
//
//   h264gpu --spv DIR [--md5] [-o out.yuv] [--frames N] [--timing] clip.h264
//   h264gpu --md5-yuv W H file|-      per-frame MD5 of raw yuv420p (references)
//
// MD5 lines: "frame N <Y+U+V> <Y> <U> <V>" over the cropped picture.
// SPDX-License-Identifier: BSD-2-Clause
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "h264vk/h264vk.h"
#include "h264vk/recon.h"
#include "md5.h"
#include "vk_setup.h"

extern "C" {
#include "libavcodec/avcodec.h"
#include "libavutil/dict.h"
#include "libavutil/frame.h"
}

namespace {

double NowMs() {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Usage() {
  fprintf(stderr,
          "usage: h264gpu --spv DIR [--md5] [-o out.yuv] [--frames N] [--timing] [--frames-in-flight N] [--no-merge] clip.h264\n"
          "       h264gpu --md5-yuv W H file|-\n"
          "       h264gpu --md5-y4m file|-\n");
}

struct PlaneView {
  const uint8_t *p;
  size_t stride;
  int w, h;
};

void PrintMd5(int n, const PlaneView pl[3], FILE *yuv) {
  Md5 all, each[3];
  for (int c = 0; c < 3; ++c)
    for (int y = 0; y < pl[c].h; ++y) {
      const uint8_t *row = pl[c].p + size_t(y) * pl[c].stride;
      all.Update(row, size_t(pl[c].w));
      each[c].Update(row, size_t(pl[c].w));
      if (yuv) fwrite(row, 1, size_t(pl[c].w), yuv);
    }
  printf("frame %d %s %s %s %s\n", n, all.HexDigest().c_str(), each[0].HexDigest().c_str(),
         each[1].HexDigest().c_str(), each[2].HexDigest().c_str());
}

int Md5Yuv(int w, int h, const char *path) {
  FILE *f = strcmp(path, "-") ? fopen(path, "rb") : stdin;
  if (!f) return 1;
  const int cw = (w + 1) / 2, ch = (h + 1) / 2;
  std::vector<uint8_t> buf(size_t(w) * h + 2 * size_t(cw) * ch);
  int n = 0;
  while (fread(buf.data(), 1, buf.size(), f) == buf.size()) {
    PlaneView pl[3] = {{buf.data(), size_t(w), w, h},
                       {buf.data() + size_t(w) * h, size_t(cw), cw, ch},
                       {buf.data() + size_t(w) * h + size_t(cw) * ch, size_t(cw), cw, ch}};
    PrintMd5(n++, pl, nullptr);
  }
  return 0;
}

// Per-frame MD5 of a yuv4mpeg (4:2:0, 8-bit) stream.
int Md5Y4m(const char *path) {
  FILE *f = strcmp(path, "-") ? fopen(path, "rb") : stdin;
  if (!f) return 1;
  char line[512];
  if (!fgets(line, sizeof(line), f)) return 1;
  int w = 0, h = 0;
  for (char *t = strtok(line, " \n"); t; t = strtok(nullptr, " \n")) {
    if (t[0] == 'W') w = atoi(t + 1);
    if (t[0] == 'H') h = atoi(t + 1);
  }
  if (w <= 0 || h <= 0) return 1;
  const int cw = (w + 1) / 2, ch = (h + 1) / 2;
  std::vector<uint8_t> buf(size_t(w) * h + 2 * size_t(cw) * ch);
  int n = 0;
  while (fgets(line, sizeof(line), f) && !strncmp(line, "FRAME", 5)) {
    if (fread(buf.data(), 1, buf.size(), f) != buf.size()) break;
    PlaneView pl[3] = {{buf.data(), size_t(w), w, h},
                       {buf.data() + size_t(w) * h, size_t(cw), cw, ch},
                       {buf.data() + size_t(w) * h + size_t(cw) * ch, size_t(cw), cw, ch}};
    PrintMd5(n++, pl, nullptr);
  }
  return 0;
}

}  // namespace

int main(int argc, char **argv) {
  std::string spv, out, clip;
  bool md5 = false, timing = false, merge = true;
  int max_frames = -1, in_flight = 3;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--md5-y4m" && i + 1 < argc) return Md5Y4m(argv[i + 1]);
    if (a == "--md5-yuv" && i + 3 < argc) return Md5Yuv(atoi(argv[i + 1]), atoi(argv[i + 2]), argv[i + 3]);
    if (a == "--spv" && i + 1 < argc) spv = argv[++i];
    else if (a == "-o" && i + 1 < argc) out = argv[++i];
    else if (a == "--frames" && i + 1 < argc) max_frames = atoi(argv[++i]);
    else if (a == "--frames-in-flight" && i + 1 < argc) in_flight = atoi(argv[++i]);
    else if (a == "--md5") md5 = true;
    else if (a == "--timing") timing = true;
    else if (a == "--no-merge") merge = false;
    else if (!a.empty() && a[0] != '-') clip = a;
    else {
      Usage();
      return 2;
    }
  }
  if (spv.empty() || clip.empty()) {
    Usage();
    return 2;
  }
  std::ifstream in(clip, std::ios::binary);
  std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (data.empty()) {
    fprintf(stderr, "cannot read %s\n", clip.c_str());
    return 1;
  }

  const double t_start = NowMs();
  VkSetup vk;
  std::string err;
  if (!vk.Create(err)) {
    fprintf(stderr, "vulkan: %s\n", err.c_str());
    return 1;
  }
  h264vk::DeviceCreateInfo ci;
  ci.gipa = vk.gipa;
  ci.instance = vk.instance;
  ci.phys = vk.phys;
  ci.device = vk.device;
  ci.queue = vk.queue;
  ci.family = vk.family;
  ci.timing = timing;
  ci.frames_in_flight = in_flight;
  ci.load_spirv = [&](const std::string &name, std::vector<uint32_t> &words) {
    std::ifstream f(spv + "/" + name + ".spv", std::ios::binary);
    std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (b.empty() || b.size() % 4) return false;
    words.resize(b.size() / 4);
    memcpy(words.data(), b.data(), b.size());
    return true;
  };
  h264vk::Backend be;
  if (!be.Init(ci, err)) {
    fprintf(stderr, "h264vk: %s\n", err.c_str());
    return 1;
  }
  fprintf(stderr, "device: %s (%s)\n", vk.name.c_str(), vk.driver.c_str());
  {
    h264vk::Recon recon(be, merge);
    ff_h264gpu_hooks = recon.hooks();
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    AVCodecParserContext *parser = av_parser_init(AV_CODEC_ID_H264);
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    ctx->opaque = &recon;
    ctx->get_buffer2 = h264vk::Recon::GetBuffer;
    ctx->thread_count = 1;
    ctx->flags |= AV_CODEC_FLAG_UNALIGNED;  // exact crop offsets, as the reference
    // Output delay from the SPS (level limits) instead of the low-delay
    // heuristic that drops late frames; the references use -strict strict too.
    ctx->strict_std_compliance = FF_COMPLIANCE_STRICT;
    AVDictionary *opts = nullptr;
    av_dict_set(&opts, "enable_er", "0", 0);
    if (avcodec_open2(ctx, codec, &opts) < 0) {
      fprintf(stderr, "avcodec_open2 failed\n");
      return 1;
    }
    av_dict_free(&opts);
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    FILE *yuv = out.empty() ? nullptr : fopen(out.c_str(), "wb");
    int frames = 0;
    double decode_ms = 0, output_ms = 0;
    bool stop = false;
    auto drain = [&](bool) {
      while (!stop) {
        double t0 = NowMs();
        int r = avcodec_receive_frame(ctx, frame);
        decode_ms += NowMs() - t0;
        if (r < 0) break;
        double t1 = NowMs();
        h264vk::Recon::View v;
        if (!recon.Map(frame, v)) {
          fprintf(stderr, "frame %d: no GPU picture\n", frames);
        } else if (md5 || yuv) {
          const int cw = (v.width + 1) / 2, ch = (v.height + 1) / 2;
          PlaneView pl[3] = {{v.plane[0], v.stride[0], v.width, v.height},
                             {v.plane[1], v.stride[1], cw, ch},
                             {v.plane[2], v.stride[2], cw, ch}};
          if (md5)
            PrintMd5(frames, pl, yuv);
          else
            for (int c = 0; c < 3; ++c)
              for (int y = 0; y < pl[c].h; ++y) fwrite(pl[c].p + y * pl[c].stride, 1, size_t(pl[c].w), yuv);
        }
        output_ms += NowMs() - t1;
        av_frame_unref(frame);
        if (++frames == max_frames) stop = true;
      }
    };
    size_t pos = 0;
    const double t_dec = NowMs();
    while (!stop && !recon.failed()) {
      uint8_t *pd = nullptr;
      int ps = 0;
      const bool eof = pos >= data.size();
      double t0 = NowMs();
      int used = av_parser_parse2(parser, ctx, &pd, &ps, eof ? nullptr : data.data() + pos,
                                  eof ? 0 : int(data.size() - pos), AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
      decode_ms += NowMs() - t0;
      pos += size_t(used);
      if (ps > 0) {
        pkt->data = pd;
        pkt->size = ps;
        t0 = NowMs();
        int r = avcodec_send_packet(ctx, pkt);
        decode_ms += NowMs() - t0;
        if (r < 0 && r != AVERROR(EAGAIN)) fprintf(stderr, "send_packet: error %d\n", r);
        drain(false);
      }
      if (eof && ps == 0) break;
    }
    if (!recon.failed()) {
      avcodec_send_packet(ctx, nullptr);
      drain(true);
    }
    be.WaitIdle();
    const double t_end = NowMs();
    if (yuv) fclose(yuv);
    if (recon.failed()) fprintf(stderr, "UNSUPPORTED/ERROR: %s\n", recon.error().c_str());
    const auto &st = be.stats();
    const double wall = t_end - t_dec;
    const double n = frames ? frames : 1;
    printf("RESULT frames=%d wall_ms=%.1f fps=%.2f total_with_setup_ms=%.1f\n", frames, wall, frames * 1000.0 / wall,
           t_end - t_start);
    if (timing) {
      printf("CPU decode_call_ms_per_frame=%.3f (parse + record + submit + gpu waits) record_ms_per_pic=%.3f "
             "gpu_wait_ms_per_frame=%.3f output_ms_per_frame=%.3f\n",
             decode_ms / n, recon.record_ms() / (st.pictures ? st.pictures : 1), st.gpu_wait_ms / n, output_ms / n);
      printf("GPU pictures=%llu dispatches_per_picture=%.1f barriers_per_picture=%.1f\n",
             (unsigned long long)st.pictures, double(st.dispatches) / (st.pictures ? st.pictures : 1),
             double(st.barriers) / (st.pictures ? st.pictures : 1));
      printf(merge ? "STAGES gpu_ms_per_picture inter=%.3f intra_lead=%.3f intra+deblock=%.3f\n"
                   : "STAGES gpu_ms_per_picture inter=%.3f intra=%.3f deblock=%.3f\n",
             st.stage_ms[0] / (st.pictures ? st.pictures : 1), st.stage_ms[1] / (st.pictures ? st.pictures : 1),
             st.stage_ms[2] / (st.pictures ? st.pictures : 1));
    }
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    av_parser_close(parser);
    ff_h264gpu_hooks = nullptr;
    if (recon.failed()) {
      be.Destroy();
      vk.Destroy();
      return 3;
    }
  }
  be.Destroy();
  vk.Destroy();
  return 0;
}

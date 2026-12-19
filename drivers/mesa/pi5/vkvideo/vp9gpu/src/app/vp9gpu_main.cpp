// vp9gpu test decoder: CPU entropy decoding (libvpx), Vulkan compute
// reconstruction. Prints one MD5 per shown frame like
// `vpxdec --md5 -o frame-%4.raw` (planes at crop size, 16-bit little-endian
// samples for 10/12-bit), and optional per-stage timings.
//   vp9gpu [--md5] [--timing] [--frames N] [--shaders DIR] [--check FILE.md5]
//          [--out FILE.yuv] INPUT.ivf|INPUT.webm
// SPDX-License-Identifier: BSD-3-Clause
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "app/ivf.h"
#include "app/md5.h"
#include "app/vk_setup.h"
#include "vp9vk/decoder.h"

#include "./webmdec.h"

namespace {

int Usage() {
  fprintf(stderr,
          "usage: vp9gpu [--md5] [--timing] [--frames N] [--shaders DIR] [--check FILE.md5]\n"
          "              [--out FILE.yuv] INPUT.ivf|INPUT.webm\n");
  return 2;
}

// Reads IVF or WebM frames.
class Input {
 public:
  ~Input() {
    if (webm_open_) webm_free(&webm_);
    if (vpx_.file) fclose(vpx_.file);
  }
  bool Open(const std::string &path) {
    if (ivf_.Open(path)) {
      is_ivf_ = true;
      return true;
    }
    vpx_ = VpxInputContext{};
    vpx_.filename = path.c_str();
    vpx_.file = fopen(path.c_str(), "rb");
    if (!vpx_.file) return false;
    webm_ = WebmInputContext{};
    if (!file_is_webm(&webm_, &vpx_)) return false;
    webm_open_ = true;
    return true;
  }
  bool Next(std::vector<uint8_t> &frame) {
    if (is_ivf_) return ivf_.Next(frame);
    uint8_t *buf = nullptr;
    size_t size = 0;
    const int r = webm_read_frame(&webm_, &buf, &size);
    if (r != 0) return false;
    frame.assign(buf, buf + size);
    return true;
  }

 private:
  bool is_ivf_ = false;
  IvfReader ivf_;
  VpxInputContext vpx_{};
  WebmInputContext webm_{};
  bool webm_open_ = false;
};

std::string FrameMd5(const vp9gpu::OutputFrame &o, FILE *out) {
  Md5 md5;
  const int bytes = o.bd > 8 ? 2 : 1;
  for (int p = 0; p < 3; ++p) {
    const int w = p ? (o.width + o.ss_x) >> o.ss_x : o.width;
    const int h = p ? (o.height + o.ss_y) >> o.ss_y : o.height;
    const uint8_t *src = static_cast<const uint8_t *>(o.plane[p]);
    for (int y = 0; y < h; ++y) {
      const uint8_t *row = src + size_t(y) * o.stride[p] * bytes;
      md5.Update(row, size_t(w) * bytes);
      if (out) fwrite(row, 1, size_t(w) * bytes, out);
    }
  }
  return md5.HexDigest();
}

}  // namespace

int main(int argc, char **argv) {
  bool print_md5 = false, timing = false;
  long max_frames = -1;
  std::string shaders, input, check, outpath;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--md5") print_md5 = true;
    else if (a == "--timing") timing = true;
    else if (a == "--frames" && i + 1 < argc) max_frames = atol(argv[++i]);
    else if (a == "--shaders" && i + 1 < argc) shaders = argv[++i];
    else if (a == "--check" && i + 1 < argc) check = argv[++i];
    else if (a == "--out" && i + 1 < argc) outpath = argv[++i];
    else if (!a.empty() && a[0] != '-' && input.empty()) input = a;
    else return Usage();
  }
  if (input.empty()) return Usage();
  if (shaders.empty()) {
    const char *env = getenv("VP9GPU_SHADERS");
    shaders = env ? env : "shaders";
  }
  std::vector<std::string> expect;
  if (!check.empty()) {
    FILE *cf = fopen(check.c_str(), "r");
    if (!cf) {
      fprintf(stderr, "cannot open %s\n", check.c_str());
      return 1;
    }
    char line[512];
    while (fgets(line, sizeof(line), cf)) {
      char h[64];
      if (sscanf(line, "%63s", h) == 1 && strlen(h) == 32) expect.push_back(h);
    }
    fclose(cf);
  }
  Input in;
  if (!in.Open(input)) {
    fprintf(stderr, "cannot open %s as IVF or WebM\n", input.c_str());
    return 1;
  }
  VkSetup vk;
  std::string err;
  if (!vk.Create(err)) {
    fprintf(stderr, "vulkan: %s\n", err.c_str());
    return 1;
  }
  fprintf(stderr, "device: %s (%s)\n", vk.name.c_str(), vk.driver.c_str());
  int rc = 0;
  {
    vp9gpu::Decoder dec;
    vp9gpu::DeviceInfo di;
    di.gipa = vk.gipa;
    di.instance = vk.instance;
    di.phys = vk.phys;
    di.device = vk.device;
    di.queue = vk.queue;
    di.family = vk.family;
    if (!dec.Init(di, shaders, timing, err)) {
      fprintf(stderr, "init: %s\n", err.c_str());
      vk.Destroy();
      return 1;
    }
    FILE *out = outpath.empty() ? nullptr : fopen(outpath.c_str(), "wb");
    long shown = 0, mismatches = 0;
    std::vector<uint8_t> frame;
    long packets = 0;
    const auto t0 = std::chrono::steady_clock::now();
    auto on_frame = [&](const vp9gpu::OutputFrame &o) {
      const std::string h = FrameMd5(o, out);
      if (print_md5) printf("%s  frame-%ldx%d-%04ld\n", h.c_str(), long(o.width), o.height, shown);
      if (!expect.empty()) {
        if (shown >= long(expect.size()) || expect[size_t(shown)] != h) {
          if (mismatches < 10)
            fprintf(stderr, "MISMATCH frame %ld: got %s want %s\n", shown, h.c_str(),
                    shown < long(expect.size()) ? expect[size_t(shown)].c_str() : "(none)");
          ++mismatches;
        }
      }
      ++shown;
    };
    while ((max_frames < 0 || shown < max_frames) && in.Next(frame)) {
      ++packets;
      if (!dec.Decode(frame.data(), frame.size(), on_frame, err)) {
        fprintf(stderr, "decode error at packet %ld: %s\n", packets - 1, err.c_str());
        rc = 1;
        break;
      }
    }
    const double total =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (out) fclose(out);
    const vp9gpu::Stats &s = dec.stats();
    if (timing) {
      const int n = s.frames_decoded > 0 ? s.frames_decoded : 1;
      fprintf(stderr,
              "timing: %d coded / %d shown frames, %.1f ms total, %.2f fps shown\n"
              "  per coded frame: parse %.2f ms, record+upload %.2f ms, gpu wait %.2f ms\n"
              "  gpu stages (timestamps): inter %.2f, transform %.2f, intra %.2f, loopfilter %.2f ms\n",
              s.frames_decoded, s.frames_shown, total, s.frames_shown * 1000.0 / total,
              s.parse_ms / n, s.record_ms / n, s.wait_ms / n, s.gpu_ms[0] / n, s.gpu_ms[1] / n,
              s.gpu_ms[2] / n, s.gpu_ms[3] / n);
    }
    if (!expect.empty()) {
      if (shown != long(expect.size())) {
        fprintf(stderr, "frame count %ld, expected %zu\n", shown, expect.size());
        if (max_frames < 0) ++mismatches;
      }
      fprintf(stderr, "%s: %ld frames, %ld mismatches\n", mismatches ? "FAIL" : "PASS", shown,
              mismatches);
      if (mismatches) rc = 1;
    }
  }
  vk.Destroy();
  return rc;
}

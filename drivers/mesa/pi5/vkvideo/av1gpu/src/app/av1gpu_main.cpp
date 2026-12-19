// av1gpu: standalone test decoder. CPU entropy decoding (libaom-derived
// av1-xbox-one libav1), reconstruction in Vulkan compute (av1vk backend).
//
//   av1gpu [options] clip.ivf
//     -o FILE         write frames as planar YUV (8-bit, or 16-bit LE above 8)
//     --md5           print "frame N <md5>" per output frame (Y, U, V cropped)
//     --frames N      stop after N input frames
//     --threads N     tile threads for entropy decoding (default 4)
//     --spv DIR       directory with <shader>.spv (default ./spv)
//     --timing        GPU timestamps around each stage, printed at the end
//     --barrier-all   debug: memory barrier after every dispatch
//     --sync-each     debug: submit + wait after every dispatch and log it
//     --bitdepth N    size frame buffers for 8 or 10 bits (default 10)
//     --pipeline-threads N  threads that build compute pipelines (default 4)
//   av1gpu --md5-yuv W H BITS FILE|-   per-frame md5 of raw planar 4:2:0 YUV
//
// SPDX-License-Identifier: BSD-2-Clause
#include <execinfo.h>
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>
#include <time.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "av1vk/av1gpu_stats.h"
#include "av1vk/av1vk.h"
#include "ivf.h"
#include "md5.h"
#include "vk_setup.h"

extern "C" {
#include "aom/aom_decoder.h"
#include "aom/aomdx.h"
}

namespace {

using Clock = std::chrono::steady_clock;
double Ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }
double ThreadCpuMs() {
  timespec ts;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
  return ts.tv_sec * 1e3 + ts.tv_nsec * 1e-6;
}
double ProcessCpuMs() {
  rusage ru;
  getrusage(RUSAGE_SELF, &ru);
  return (ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1e3 + (ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) * 1e-3;
}

struct Options {
  std::string input, output, spv = "spv";
  bool md5 = false, timing = false, barrier_all = false, sync_each = false;
  int frames = -1, threads = 4, bitdepth = 10, pipeline_threads = 4;
};

// Host-visible buffers the decoder copies finished frames into.
struct OutputPool {
  av1vk::Device *dev = nullptr;
  std::mutex m;
  std::vector<av1vk::Buffer *> all, free_list;
  int failures = 0;

  static int Get(void *priv, size_t size, uint16_t, uint16_t, frame_buffer_type, av1_decoded_frame_buffer_t *fb) {
    OutputPool *p = static_cast<OutputPool *>(priv);
    std::lock_guard<std::mutex> lock(p->m);
    av1vk::Buffer *b = nullptr;
    for (size_t i = 0; i < p->free_list.size(); ++i) {
      if (p->free_list[i]->size() >= size) {
        b = p->free_list[i];
        p->free_list.erase(p->free_list.begin() + static_cast<long>(i));
        break;
      }
    }
    if (!b) {
      b = p->dev->CreateBuffer(size, av1vk::MemType::ReadBack, "output");
      if (!b || !b->host_ptr()) {
        p->failures++;
        return -1;
      }
      p->all.push_back(b);
    }
    fb->gpu_buffer = b;
    fb->buffer_host_ptr = b->host_ptr();
    fb->buffer_size = b->size();
    fb->priv = b;
    return 0;
  }
  static int Release(void *priv, void *buffer_priv) {
    OutputPool *p = static_cast<OutputPool *>(priv);
    std::lock_guard<std::mutex> lock(p->m);
    if (buffer_priv) p->free_list.push_back(static_cast<av1vk::Buffer *>(buffer_priv));
    return 0;
  }
};

const char *StageName(int s) {
  switch (s) {
    case AV1GPU_STAGE_PRED_BLOCKS: return "pred-blocks";
    case AV1GPU_STAGE_IDCT: return "idct";
    case AV1GPU_STAGE_INTER: return "inter";
    case AV1GPU_STAGE_INTRA: return "intra+recon";
    case AV1GPU_STAGE_LOOPFILTER: return "loopfilter";
    case AV1GPU_STAGE_CDEF: return "cdef";
    case AV1GPU_STAGE_SUPERRES: return "superres";
    case AV1GPU_STAGE_LR: return "loop-restoration";
    case AV1GPU_STAGE_EXT_BORDERS: return "ext-borders";
    case AV1GPU_STAGE_FILMGRAIN: return "film-grain";
    case AV1GPU_STAGE_COPY_PLANE: return "copy-plane";
    case AV1GPU_STAGE_COPY_OUT: return "copy-out";
    case AV1GPU_STAGE_END: return "end";
    default: return "other";
  }
}

void HashImage(const aom_image_t *img, Md5 &md5, FILE *out) {
  const int bps = img->bit_depth > 8 ? 2 : 1;
  for (int p = 0; p < (img->monochrome ? 1 : 3); ++p) {
    const int w = p ? (static_cast<int>(img->d_w) + 1) >> 1 : static_cast<int>(img->d_w);
    const int h = p ? (static_cast<int>(img->d_h) + 1) >> 1 : static_cast<int>(img->d_h);
    const uint8_t *row = img->planes[p];
    for (int y = 0; y < h; ++y, row += img->stride[p]) {
      md5.Update(row, static_cast<size_t>(w * bps));
      if (out) fwrite(row, 1, static_cast<size_t>(w * bps), out);
    }
  }
}

int Md5Yuv(int argc, char **argv) {
  if (argc < 6) return 2;
  const int w = atoi(argv[2]), h = atoi(argv[3]), bits = atoi(argv[4]);
  const size_t bps = bits > 8 ? 2 : 1;
  const size_t frame = bps * (static_cast<size_t>(w) * h + 2 * static_cast<size_t>((w + 1) / 2) * ((h + 1) / 2));
  FILE *f = strcmp(argv[5], "-") ? fopen(argv[5], "rb") : stdin;
  if (!f) return 1;
  std::vector<uint8_t> buf(frame);
  int n = 0;
  while (fread(buf.data(), 1, frame, f) == frame) {
    Md5 m;
    m.Update(buf.data(), frame);
    printf("frame %d %s\n", n++, m.HexDigest().c_str());
  }
  return 0;
}

bool ParseArgs(int argc, char **argv, Options &o) {
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> const char * { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "-o") o.output = next();
    else if (a == "--md5") o.md5 = true;
    else if (a == "--frames") o.frames = atoi(next());
    else if (a == "--threads") o.threads = atoi(next());
    else if (a == "--spv") o.spv = next();
    else if (a == "--timing") o.timing = true;
    else if (a == "--barrier-all") o.barrier_all = true;
    else if (a == "--sync-each") o.sync_each = true;
    else if (a == "--bitdepth") o.bitdepth = atoi(next());
    else if (a == "--pipeline-threads") o.pipeline_threads = atoi(next());
    else if (!a.empty() && a[0] != '-') o.input = a;
    else {
      fprintf(stderr, "unknown option %s\n", a.c_str());
      return false;
    }
  }
  return !o.input.empty();
}

void CrashHandler(int sig) {
  void *frames[64];
  const int n = backtrace(frames, 64);
  dprintf(2, "av1gpu: signal %d, backtrace:\n", sig);
  backtrace_symbols_fd(frames, n, 2);
  _exit(128 + sig);
}

}  // namespace

int main(int argc, char **argv) {
  signal(SIGSEGV, CrashHandler);
  signal(SIGBUS, CrashHandler);
  signal(SIGABRT, CrashHandler);
  if (argc > 1 && !strcmp(argv[1], "--md5-yuv")) return Md5Yuv(argc, argv);
  Options o;
  if (!ParseArgs(argc, argv, o)) {
    fprintf(stderr, "usage: av1gpu [-o out.yuv] [--md5] [--frames N] [--threads N] [--spv DIR] [--timing] clip.ivf\n");
    return 2;
  }
  IvfReader ivf;
  if (!ivf.Open(o.input)) {
    fprintf(stderr, "cannot open %s\n", o.input.c_str());
    return 1;
  }
  const auto t_start = Clock::now();
  VkSetup vk;
  std::string err;
  if (!vk.Create(err)) {
    fprintf(stderr, "vulkan: %s\n", err.c_str());
    return 1;
  }
  fprintf(stderr, "device: %s (%s)\n", vk.name.c_str(), vk.driver.c_str());

  av1vk::DeviceCreateInfo dci;
  dci.instance = vk.instance;
  dci.physical_device = vk.phys;
  dci.device = vk.device;
  dci.queue = vk.queue;
  dci.queue_family_index = vk.family;
  dci.get_instance_proc_addr = vk.gipa;
  dci.timestamps = o.timing;
  dci.barrier_all = o.barrier_all;
  dci.sync_each = o.sync_each;
  const std::string spv_dir = o.spv;
  dci.spirv_loader = [spv_dir](const std::string &name, std::vector<uint32_t> &code) {
    FILE *f = fopen((spv_dir + "/" + name + ".spv").c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    code.resize(static_cast<size_t>(n) / 4);
    const bool ok = fread(code.data(), 4, code.size(), f) == code.size();
    fclose(f);
    return ok;
  };
  av1vk::Device dev;
  if (!dev.Init(dci)) {
    fprintf(stderr, "av1vk: %s\n", dev.error.c_str());
    return 1;
  }
  const auto t_pipes = Clock::now();
  void *shaders = av1_create_pipeline_cache_handle(&dev, o.pipeline_threads);
  if (!shaders) {
    fprintf(stderr, "pipeline creation failed: %s\n", dev.error.c_str());
    return 1;
  }

  OutputPool pool;
  pool.dev = &dev;
  av1gpu_stats stats{};
  aom_codec_dec_cfg_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.width = static_cast<unsigned>(ivf.width());
  cfg.height = static_cast<unsigned>(ivf.height());
  cfg.bitdepth = static_cast<unsigned>(o.bitdepth);
  cfg.threads = static_cast<unsigned>(o.threads);
  cfg.cfg.ext_partition = 1;
  cfg.allow_lowbitdepth = 1;
  cfg.out_buffers_cb.get_out_buffer_cb = OutputPool::Get;
  cfg.out_buffers_cb.release_out_buffer_cb = OutputPool::Release;
  cfg.out_buffers_cb.out_buffers_priv = &pool;
  av1_codec_query_memory_requirements(&cfg);
  std::vector<uint8_t> host_mem(cfg.host_size, 0);
  cfg.host_memory = host_mem.data();
  cfg.gpu_device = &dev;
  cfg.gpu_stats = &stats;
  cfg.dxPsos = shaders;
  aom_codec_ctx_t ctx;
  memset(&ctx, 0, sizeof(ctx));
  if (aom_codec_dec_init(&ctx, aom_codec_av1_dx(), &cfg, 0)) {
    fprintf(stderr, "decoder init failed: %s (%s)\n", aom_codec_error(&ctx),
            dev.error.empty() ? "-" : dev.error.c_str());
    return 1;
  }
  const auto t_ready = Clock::now();
  fprintf(stderr, "init: vulkan %.0f ms, pipelines+decoder %.0f ms, host memory %zu MB\n", Ms(t_pipes - t_start),
          Ms(t_ready - t_pipes), cfg.host_size >> 20);

  FILE *out = nullptr;
  if (!o.output.empty()) {
    out = fopen(o.output.c_str(), "wb");
    if (!out) {
      fprintf(stderr, "cannot write %s\n", o.output.c_str());
      return 1;
    }
  }

  int in_frames = 0, out_frames = 0, errors = 0;
  double decode_ms = 0, decode_cpu_ms = 0, output_ms = 0, max_decode_ms = 0;
  auto drain = [&](bool final) {
    aom_codec_iter_t iter = nullptr;
    aom_image_t *img;
    while ((img = aom_codec_get_frame(&ctx, &iter))) {
      const auto t0 = Clock::now();
      dev.InvalidateHost(static_cast<av1vk::Buffer *>(img->fb2_priv), 0, 0);
      Md5 m;
      HashImage(img, m, out);
      if (o.md5) printf("frame %d %s\n", out_frames, m.HexDigest().c_str());
      OutputPool::Release(&pool, img->fb2_priv);
      ++out_frames;
      output_ms += Ms(Clock::now() - t0);
    }
    (void)final;
  };
  const double cpu0 = ProcessCpuMs();
  const auto t_dec0 = Clock::now();
  std::vector<uint8_t> frame;
  while ((o.frames < 0 || in_frames < o.frames) && ivf.Next(frame)) {
    const auto t0 = Clock::now();
    const double c0 = ThreadCpuMs();
    if (aom_codec_decode(&ctx, frame.data(), frame.size(), nullptr)) {
      fprintf(stderr, "frame %d: decode error %s\n", in_frames, aom_codec_error(&ctx));
      ++errors;
      break;
    }
    const double d = Ms(Clock::now() - t0);
    decode_ms += d;
    decode_cpu_ms += ThreadCpuMs() - c0;
    if (d > max_decode_ms) max_decode_ms = d;
    ++in_frames;
    drain(false);
  }
  aom_codec_decode(&ctx, nullptr, 0, nullptr);  // flush: waits for the GPU
  drain(true);
  const auto t_dec1 = Clock::now();
  const double cpu1 = ProcessCpuMs();
  if (out) fclose(out);

  const double wall = Ms(t_dec1 - t_dec0);
  printf("RESULT input=%s frames_in=%d frames_out=%d errors=%d gpu_errors=%llu wall_ms=%.1f fps=%.2f\n",
         o.input.c_str(), in_frames, out_frames, errors, static_cast<unsigned long long>(stats.gpu_errors), wall,
         out_frames ? out_frames * 1000.0 / wall : 0.0);
  printf("CPU decode_call_ms/frame=%.2f (max %.1f) decode_thread_cpu_ms/frame=%.2f record_ms/frame=%.2f "
         "output_ms/frame=%.2f process_cpu_ms/frame=%.2f threads=%d\n",
         in_frames ? decode_ms / in_frames : 0, max_decode_ms, in_frames ? decode_cpu_ms / in_frames : 0,
         stats.submits ? stats.record_ms / stats.submits : 0, out_frames ? output_ms / out_frames : 0,
         in_frames ? (cpu1 - cpu0) / in_frames : 0, o.threads);
  printf("GPU submits=%llu dispatches/submit=%.1f barriers/submit=%.1f\n",
         static_cast<unsigned long long>(stats.submits),
         stats.submits ? static_cast<double>(stats.dispatches) / stats.submits : 0,
         stats.submits ? static_cast<double>(stats.barriers) / stats.submits : 0);
  if (o.timing && stats.gpu_frames) {
    double total = 0;
    for (int s = 0; s < AV1GPU_STAGES; ++s) total += stats.stage_ms[s];
    printf("STAGES frames=%llu total_gpu_ms/frame=%.3f", static_cast<unsigned long long>(stats.gpu_frames),
           total / stats.gpu_frames);
    for (int s = 1; s < AV1GPU_STAGES; ++s)
      if (stats.stage_ms[s] > 0) printf(" %s=%.3f", StageName(s), stats.stage_ms[s] / stats.gpu_frames);
    printf("\n");
  }
  aom_codec_destroy(&ctx);
  av1_destroy_pipeline_cache_handle(shaders);
  for (av1vk::Buffer *b : pool.all) dev.DestroyBuffer(b);
  dev.Release();
  vk.Destroy();
  return errors || stats.gpu_errors ? 1 : 0;
}

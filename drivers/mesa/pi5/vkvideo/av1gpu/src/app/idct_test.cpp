// Shader unit test: runs each inverse-transform compute shader on random
// coefficients through the av1vk backend and compares the residuals with
// libaom's C inverse transform (av1_inv_txfm2d_add_*_c, compiled into the core).
//   av1gpu_idct_test --spv DIR [--only idct8x8] [--blocks N] [--seed S]
// Small, bounded dispatches: the first thing to run on a new GPU/driver.
// SPDX-License-Identifier: BSD-2-Clause
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "av1vk/av1vk.h"
#include "vk_setup.h"

extern "C" {
#include "av1/common/blockd.h"
#include "av1/common/scan.h"
typedef void (*InvTxfmFn)(const int32_t *input, uint16_t *output, int stride, TX_TYPE tx_type, int bd);
#define DECL(w, h) void av1_inv_txfm2d_add_##w##x##h##_c(const int32_t *, uint16_t *, int, TX_TYPE, int);
DECL(4, 4) DECL(8, 8) DECL(16, 16) DECL(32, 32) DECL(64, 64) DECL(4, 8) DECL(8, 4) DECL(8, 16) DECL(16, 8)
DECL(16, 32) DECL(32, 16) DECL(32, 64) DECL(64, 32) DECL(4, 16) DECL(16, 4) DECL(8, 32) DECL(32, 8) DECL(16, 64)
DECL(64, 16)
#undef DECL
}

namespace {

// libaom TX_SIZE order
const InvTxfmFn kRef[TX_SIZES_ALL] = {
    av1_inv_txfm2d_add_4x4_c,   av1_inv_txfm2d_add_8x8_c,   av1_inv_txfm2d_add_16x16_c, av1_inv_txfm2d_add_32x32_c,
    av1_inv_txfm2d_add_64x64_c, av1_inv_txfm2d_add_4x8_c,   av1_inv_txfm2d_add_8x4_c,   av1_inv_txfm2d_add_8x16_c,
    av1_inv_txfm2d_add_16x8_c,  av1_inv_txfm2d_add_16x32_c, av1_inv_txfm2d_add_32x16_c, av1_inv_txfm2d_add_32x64_c,
    av1_inv_txfm2d_add_64x32_c, av1_inv_txfm2d_add_4x16_c,  av1_inv_txfm2d_add_16x4_c,  av1_inv_txfm2d_add_8x32_c,
    av1_inv_txfm2d_add_32x8_c,  av1_inv_txfm2d_add_16x64_c, av1_inv_txfm2d_add_64x16_c};
const int kW[TX_SIZES_ALL] = {4, 8, 16, 32, 64, 4, 8, 8, 16, 16, 32, 32, 64, 4, 16, 8, 32, 16, 64};
const int kH[TX_SIZES_ALL] = {4, 8, 16, 32, 64, 8, 4, 16, 8, 32, 16, 64, 32, 16, 4, 32, 8, 64, 16};
// same table as av1/decoder/decodetxb.c
const uint32_t kTypeFlags[TX_TYPES] = {0,        0x080000, 0x020000, 0x0A0000, 0x090000, 0x028000,
                                       0x0B8000, 0x0A8000, 0x0B0000, 0x140000, 0x040000, 0x100000,
                                       0x0C0000, 0x120000, 0x0D0000, 0x128000};
const int kScanLut[TX_TYPES] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 1, 2, 1, 2};

bool TypeAllowed(int tx, int type) {
  const int big = std::max(kW[tx], kH[tx]);
  if (big == 64) return type == DCT_DCT;
  if (big == 32) return type == DCT_DCT || type == IDTX;
  if (std::min(kW[tx], kH[tx]) == 16 && big == 16) return type <= IDTX;  // 16x16: no 1D types
  return true;
}

}  // namespace

int main(int argc, char **argv) {
  std::string spv = "spv", only;
  int nblocks = 16;
  unsigned seed = 1;
  int amp_dc = 300, amp_ac = 64;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--spv" && i + 1 < argc) spv = argv[++i];
    else if (a == "--only" && i + 1 < argc) only = argv[++i];
    else if (a == "--blocks" && i + 1 < argc) nblocks = atoi(argv[++i]);
    else if (a == "--seed" && i + 1 < argc) seed = static_cast<unsigned>(atoi(argv[++i]));
    else if (a == "--amp" && i + 2 < argc) {  // DC-only block amplitude, then random-block amplitude
      amp_dc = atoi(argv[++i]);
      amp_ac = atoi(argv[++i]);
    }
  }
  VkSetup vk;
  std::string err;
  if (!vk.Create(err)) {
    fprintf(stderr, "vulkan: %s\n", err.c_str());
    return 1;
  }
  printf("device: %s (%s)\n", vk.name.c_str(), vk.driver.c_str());
  av1vk::DeviceCreateInfo dci;
  dci.instance = vk.instance;
  dci.physical_device = vk.phys;
  dci.device = vk.device;
  dci.queue = vk.queue;
  dci.queue_family_index = vk.family;
  dci.get_instance_proc_addr = vk.gipa;
  dci.spirv_loader = [spv](const std::string &name, std::vector<uint32_t> &code) {
    FILE *f = fopen((spv + "/" + name + ".spv").c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    code.resize(static_cast<size_t>(ftell(f)) / 4);
    fseek(f, 0, SEEK_SET);
    const bool ok = fread(code.data(), 4, code.size(), f) == code.size();
    fclose(f);
    return ok;
  };
  av1vk::Device dev;
  if (!dev.Init(dci)) {
    fprintf(stderr, "av1vk: %s\n", dev.error.c_str());
    return 1;
  }
  av1vk::RootSignature *sig = dev.CreateRootSignature(1, 2, 2, 2);

  const int bd = 10, base = 512;
  const int grid = 4;  // blocks per row, each in a 64x64 cell
  const int plane_w = 64 * grid, plane_h = 64 * ((nblocks + grid - 1) / grid);
  const int res_stride = plane_w * 2;
  av1vk::Buffer *blocks = dev.CreateBuffer(16 * static_cast<size_t>(nblocks), av1vk::MemType::HostRW, "blocks");
  av1vk::Buffer *res = dev.CreateBuffer(static_cast<size_t>(res_stride) * plane_h, av1vk::MemType::ReadBack, "res");
  av1vk::Buffer *coefs =
      dev.CreateBuffer(4u * 1024 * static_cast<size_t>(nblocks) + 64, av1vk::MemType::UploadUAV, "coefs");
  av1vk::Buffer *cbuf = dev.CreateBuffer(256 + 65536 + dev.cbv_range(), av1vk::MemType::DeviceUpload, "cb");
  av1vk::CommandList cl;
  if (!blocks || !res || !coefs || !cbuf || !cl.Init(&dev, 1 << 16)) {
    fprintf(stderr, "setup failed: %s\n", dev.error.c_str());
    return 1;
  }
  std::mt19937 rng(seed);
  int failures = 0, tests = 0;
  for (int tx = 0; tx < TX_SIZES_ALL; ++tx) {
    char name[32];
    snprintf(name, sizeof(name), "idct%dx%d", kW[tx], kH[tx]);
    if (!only.empty() && only != name) continue;
    av1vk::Pipeline *pipe = dev.CreatePipeline(name, sig);
    if (!pipe) {
      printf("%s: pipeline failed: %s\n", name, dev.error.c_str());
      ++failures;
      continue;
    }
    const int w = kW[tx], h = kH[tx];
    const int cw = std::min(w, 32), ch = std::min(h, 32);  // coded coefficient area
    const int ncoded = cw * ch;
    for (int type = 0; type < TX_TYPES; ++type) {
      if (!TypeAllowed(tx, type)) continue;
      const SCAN_ORDER *so = &av1_scan_orders[tx][type];
      std::vector<std::vector<int32_t>> ref_in(nblocks);
      std::vector<int> eobs(nblocks);
      auto *bl = static_cast<tx_block_info_gpu *>(blocks->host_ptr());
      int32_t *cin = static_cast<int32_t *>(coefs->host_ptr());
      memset(cin, 0, coefs->size());
      uint32_t coef_ptr = 0;
      for (int b = 0; b < nblocks; ++b) {
        const int eob = b == 0 ? 1 : 1 + static_cast<int>(rng() % static_cast<unsigned>(ncoded));
        const int amp = b == 0 ? amp_dc : amp_ac;
        eobs[b] = eob;
        ref_in[b].assign(static_cast<size_t>(ncoded), 0);
        for (int c = 0; c < eob; ++c) {
          const int v = static_cast<int>(rng() % static_cast<unsigned>(2 * amp + 1)) - amp;
          cin[coef_ptr + c] = v;              // GPU: scan order (as decodetxb.c writes)
          ref_in[b][so->scan[c]] = v;         // libaom: coefficient position
        }
        const uint32_t coef_count = (static_cast<uint32_t>(eob) + 3) >> 2;
        const int cx = (b % grid) * 64, cy = (b / grid) * 64;
        bl[b].flags = coef_count | kTypeFlags[type] | (0u << 21) | (static_cast<uint32_t>(kScanLut[type]) << 11);
        bl[b].input_offset = coef_ptr;
        bl[b].output_pos = static_cast<uint32_t>(cx / 4) | (static_cast<uint32_t>(cy / 4) << 16);
        bl[b].sorting_idx = 0;
        coef_ptr += coef_count << 2;
      }
      dev.FlushHost(blocks, 0, 0);
      dev.FlushHost(coefs, 0, 0);
      memset(res->host_ptr(), 0x55, res->size());
      dev.FlushHost(res, 0, 0);
      // constant buffers: frame data at 0, scans at 256 (layout as dx/transform.cpp)
      uint8_t *cb = static_cast<uint8_t *>(cbuf->host_ptr());
      int32_t *fd = reinterpret_cast<int32_t *>(cb);
      memset(fd, 0, 64);
      for (int p = 0; p < 3; ++p) {
        fd[p * 4 + 0] = res_stride;
        fd[p * 4 + 1] = 0;
      }
      fd[12] = bd;
      int *scans = reinterpret_cast<int *>(cb + 256);
      for (int s = 0; s < 3; ++s) {
        int *dst = scans + s * w * h;
        const int16_t *scan = av1_idct_scans[tx][s];
        if (w > 32) {
          for (int i = 0; i < 32 * h; ++i) dst[i] = (scan[i] & 31) + (scan[i] / 32) * 64;
        } else {
          for (int i = 0; i < w * h; ++i) dst[i] = scan[i];
        }
      }
      dev.FlushHost(cbuf, 0, 0);
      const int wi_per_block = std::min(w, h);
      int inl[2] = {0, wi_per_block * nblocks};
      cl.Begin();
      cl.SetComputeRootSignature(sig);
      cl.SetPipelineState(pipe);
      cl.SetComputeRootShaderResourceView(0, blocks->GetGPUVirtualAddress());
      cl.SetComputeRootUnorderedAccessView(1, res->GetGPUVirtualAddress());
      cl.SetComputeRootUnorderedAccessView(2, coefs->GetGPUVirtualAddress());
      cl.SetComputeRootConstantBufferView(3, cbuf->GetGPUVirtualAddress() + 256);
      cl.SetComputeRootConstantBufferView(4, cbuf->GetGPUVirtualAddress());
      cl.SetComputeRoot32BitConstants(5, 2, inl, 0);
      cl.Dispatch(static_cast<uint32_t>((inl[1] + 63) / 64), 1, 1);
      cl.UavBarrier();
      cl.End();
      if (cl.Submit() != VK_SUCCESS || !cl.Wait()) {
        printf("%s type %d: submit/wait failed\n", name, type);
        return 2;
      }
      dev.InvalidateHost(res, 0, 0);
      const uint8_t *rp = static_cast<const uint8_t *>(res->host_ptr());
      int bad_blocks = 0, first_b = -1, fx = 0, fy = 0, got0 = 0, want0 = 0;
      for (int b = 0; b < nblocks; ++b) {
        std::vector<uint16_t> out(static_cast<size_t>(w * h), base);
        kRef[tx](ref_in[b].data(), out.data(), w, static_cast<TX_TYPE>(type), bd);
        const int cx = (b % grid) * 64, cy = (b / grid) * 64;
        bool bad = false;
        for (int y = 0; y < h && !bad; ++y)
          for (int x = 0; x < w; ++x) {
            int16_t g;
            memcpy(&g, rp + (cy + y) * res_stride + (cx + x) * 2, 2);
            const int want = out[y * w + x] - base;
            if (g != want && out[y * w + x] != 0 && out[y * w + x] != (1 << bd) - 1) {
              if (first_b < 0) {
                first_b = b;
                fx = x;
                fy = y;
                got0 = g;
                want0 = want;
              }
              bad = true;
              break;
            }
          }
        bad_blocks += bad;
      }
      ++tests;
      if (bad_blocks) {
        ++failures;
        printf("FAIL %s type %d: %d/%d blocks differ; block %d eob %d (%d,%d) got %d want %d\n", name, type,
               bad_blocks, nblocks, first_b, eobs[first_b], fx, fy, got0, want0);
      }
    }
    printf("%s done\n", name);
    fflush(stdout);
  }
  printf("IDCT_TEST tests=%d failures=%d\n", tests, failures);
  cl.Release();
  dev.Release();
  vk.Destroy();
  return failures ? 1 : 0;
}

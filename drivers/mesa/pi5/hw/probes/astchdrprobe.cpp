// SPDX-License-Identifier: MIT
// Pi 5 hw lane: AUDIT row 12, HDR ASTC decoded by a V3D compute shader.
// Runs the GL lane's shader build (gl46 0065: Mesa's compiler/glsl/astc_decoder.glsl with
// COMMAND_ASTC_FP16, rgba16ui output of FP16 bits) exactly as st dispatches it, on 2D blocks of
// every ASTC size, and compares every output texel bit for bit with ARM astcenc's HDR-profile
// RGBA16F decode (gl46 0060, util_astc_decode). Then times a large image on the GPU against the CPU.
// Blocks: random 128-bit words; the ones astcenc decodes without error are kept so the mix is
// valid LDR and HDR blocks of every endpoint mode (counts printed), plus HDR and LDR void-extent
// blocks; a share of error blocks stays in, where both decoders must give NaN.
// 3D blocks (hw lane, COMMAND_ASTC_3D): every 3D block size through the 3D variant of the same
// shader (simplex weight infill, partition hash in the shader, 3D void extent), against astcenc too.
// The shader's defines slot (%s) comes first, then the block width and height.
// Usage: astchdrprobe SHADER.glsl [blocks_per_side=48] [time_side=2048] [only=2d|3d|WxHxD,...]  (ASTC_FAST=1: one-pass path)
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <vector>
#include "util/texcompress_astc_full.h"
#include "util/texcompress_astc_luts.h"
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
using clk = std::chrono::steady_clock;
static double ms(clk::time_point a, clk::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }

static std::string src_fmt;
// ASTC_PACK=2: the fast path's two-texels-per-lane packing (must match the shader's BPW).
static int fast_pack() { const char *e = getenv("ASTC_PACK"); return e ? atoi(e) : 1; }
static GLuint program(unsigned bw, unsigned bh, unsigned bd) {
  std::vector<char> buf(src_fmt.size() + 256);
  char defs[256];
  if (bd > 1) snprintf(defs, sizeof defs, "#define COMMAND_ASTC_3D 1\n#define ASTC_BLOCK_D %u\n", bd);
  else snprintf(defs, sizeof defs, "#define COMMAND_ASTC_FP16 1\n");
  if (getenv("ASTC_FAST"))  // the shared-block fast path: 64 lanes, whole blocks per workgroup
    snprintf(defs + strlen(defs), sizeof defs - strlen(defs), "#define COMMAND_ASTC_FAST 1\n#define ASTC_BW %u\n#define ASTC_BH %u\n#define ASTC_BD %u\n#define ASTC_PACK %d\n", bw, bh, bd, fast_pack());
  snprintf(buf.data(), buf.size(), src_fmt.c_str(), defs, bw, bh);
  const char *p = buf.data();
  GLuint s = glCreateShader(GL_COMPUTE_SHADER); glShaderSource(s, 1, &p, nullptr); glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char m[4096]{}; glGetShaderInfoLog(s, sizeof m, nullptr, m); fprintf(stderr, "COMPILE %s\n", m); exit(3); }
  GLuint pr = glCreateProgram(); glAttachShader(pr, s); glLinkProgram(pr);
  glGetProgramiv(pr, GL_LINK_STATUS, &ok); CHECK(ok); return pr;
}
static GLuint tbo(const void *data, size_t size, GLenum fmt, int unit) {
  GLuint b, t; glGenBuffers(1, &b); glBindBuffer(GL_TEXTURE_BUFFER, b); glBufferData(GL_TEXTURE_BUFFER, size, data, GL_STATIC_DRAW);
  glGenTextures(1, &t); glActiveTexture(GL_TEXTURE0 + unit); glBindTexture(GL_TEXTURE_BUFFER, t); glTexBuffer(GL_TEXTURE_BUFFER, fmt, b);
  return t;
}
static GLuint tex2d(GLenum ifmt, GLenum fmt, GLenum type, int w, int h, const void *data, int unit) {
  GLuint t; glGenTextures(1, &t); glActiveTexture(GL_TEXTURE0 + unit); glBindTexture(GL_TEXTURE_2D, t);
  glTexStorage2D(GL_TEXTURE_2D, 1, ifmt, w, h);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  if (data) glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, fmt, type, data);
  return t;
}
static bool is_nan16(uint16_t h) { return (h & 0x7c00) == 0x7c00 && (h & 0x3ff); }

struct Gpu { GLuint prog, ptab; };
// Decode bx*by blocks on the GPU into W*H RGBA16 texels (FP16 bits). Returns GPU ms (glFinish).
static GLuint tex3d(GLenum ifmt, GLenum fmt, GLenum type, int w, int h, int d, const void *data, int unit) {
  GLuint t; glGenTextures(1, &t); glActiveTexture(GL_TEXTURE0 + unit); glBindTexture(GL_TEXTURE_3D, t);
  glTexStorage3D(GL_TEXTURE_3D, 1, ifmt, w, h, d);
  glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  if (data) glTexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 0, w, h, d, fmt, type, data);
  return t;
}
// bd == 1: the 2D shader (2x2 blocks a workgroup); bd > 1: the 3D variant (one block in x/y, 4 slices).
static double gpu_decode(const Gpu &g, const std::vector<uint8_t> &blocks, int bx, int by, int bz, int W, int H, int D,
                         unsigned bd, std::vector<uint16_t> *out) {
  auto t0 = clk::now();
  GLuint pay, dst;
  if (bd == 1) {
    pay = tex2d(GL_RGBA32UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT, bx, by, blocks.data(), 6);
    dst = tex2d(GL_RGBA16UI, 0, 0, W, H, nullptr, 0); glActiveTexture(GL_TEXTURE6); glBindTexture(GL_TEXTURE_2D, pay);
    glActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_2D, g.ptab);
    glBindImageTexture(7, dst, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16UI);
  } else {
    pay = tex3d(GL_RGBA32UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT, bx, by, bz, blocks.data(), 6);
    dst = tex3d(GL_RGBA16UI, 0, 0, W, H, D, nullptr, 0); glActiveTexture(GL_TEXTURE6); glBindTexture(GL_TEXTURE_3D, pay);
    glBindImageTexture(7, dst, 0, GL_TRUE, 0, GL_WRITE_ONLY, GL_RGBA16UI);
  }
  glUseProgram(g.prog);
  if (getenv("ASTC_FAST")) {
    const int texels = (W / bx) * (H / by) * (int)bd, bpw = std::clamp(64 * fast_pack() / texels, 1, 8);
    glDispatchCompute((bx + bpw - 1) / bpw, by, bz);
  } else if (bd == 1) glDispatchCompute((bx + 1) / 2, (by + 1) / 2, 1);
  else glDispatchCompute(bx, by, (D + 3) / 4);
  glMemoryBarrier(GL_ALL_BARRIER_BITS); glFinish();
  auto t1 = clk::now();
  if (out) {
    out->assign((size_t)W * H * D * 4, 0);
    GLuint fb; glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb);
    for (int z = 0; z < D; z++) {
      if (bd == 1) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst, 0);
      else glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, dst, 0, z);
      CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
      glReadPixels(0, 0, W, H, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT, out->data() + (size_t)z * W * H * 4);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0); glDeleteFramebuffers(1, &fb);
  }
  glDeleteTextures(1, &pay); glDeleteTextures(1, &dst);
  return ms(t0, t1);
}

int main(int argc, char **argv) {
  setvbuf(stdout, nullptr, _IOLBF, 0);
  CHECK(argc > 1);
  { std::ifstream f(argv[1]); CHECK(f); std::stringstream ss; ss << f.rdbuf(); src_fmt = ss.str(); }
  // ASTC_ES31=1: softpipe (device-free correctness runs on the M5) offers ES 3.1 + EXT_texture_buffer.
  const bool es31 = getenv("ASTC_ES31") != nullptr;
  if (es31) src_fmt.replace(src_fmt.find("#version 320 es"), 15, "#version 310 es\n#extension GL_EXT_texture_buffer : require");
  const int side = argc > 2 ? atoi(argv[2]) : 48, tside = argc > 3 ? atoi(argv[3]) : 2048;
  const std::string only = argc > 4 ? argv[4] : "";
  auto d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  CHECK(d && eglInitialize(d, nullptr, nullptr)); CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, es31 ? 1 : 2, EGL_NONE};
  auto c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  CHECK(c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c));
  printf("ASTCHDR renderer=%s\n", (const char *)glGetString(GL_RENDERER));
  auto &L = Granite::get_astc_luts();
  tbo(L.color_endpoint.lut, sizeof(L.color_endpoint.lut), GL_RGBA16UI, 0);
  tbo(L.color_endpoint.unquant_lut, L.color_endpoint.unquant_offset, GL_R8UI, 1);
  tbo(L.weights.lut, sizeof(L.weights.lut), GL_RGBA8UI, 2);
  tbo(L.weights.unquant_lut, L.weights.unquant_offset, GL_R8UI, 3);
  tbo(L.integer.trits_quints, sizeof(L.integer.trits_quints), GL_R16UI, 4);

  static const unsigned sizes[][3] = {{4,4,1},{5,4,1},{5,5,1},{6,5,1},{6,6,1},{8,5,1},{8,6,1},{8,8,1},{10,5,1},{10,6,1},{10,8,1},
                                      {10,10,1},{12,10,1},{12,12,1},
                                      {3,3,3},{4,3,3},{4,4,3},{4,4,4},{5,4,4},{5,5,4},{5,5,5},{6,5,5},{6,6,5},{6,6,6}};
  std::mt19937_64 rng(12345);
  size_t tot = 0, tot_exact = 0, tot_nan = 0, tot_bad = 0;
  for (auto &s : sizes) {
    const unsigned bw = s[0], bh = s[1], bd = s[2];
    if ((only == "2d" && bd > 1) || (only == "3d" && bd == 1)) continue;
    if (only.find('x') != std::string::npos) {  // a list of sizes, e.g. "4x4x1,6x6x1"
      char sz[32]; snprintf(sz, sizeof sz, "%ux%ux%u", bw, bh, bd);
      if (("," + only + ",").find("," + std::string(sz) + ",") == std::string::npos) continue;
    }
    auto tc0 = clk::now();
    Gpu g; g.prog = program(bw, bh, bd); g.ptab = 0;
    printf("ASTCHDR %ux%ux%u compile+link %.0f ms\n", bw, bh, bd, ms(tc0, clk::now()));
    if (bd == 1) {
      auto &pt = L.get_partition_table(bw, bh);
      g.ptab = tex2d(GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, pt.lut_width, pt.lut_height, pt.lut_buffer.data(), 5);
    }
    // 3D: side/3 blocks per axis (so about as many blocks as 2D gets).
    const int bx = bd == 1 ? side : side / 3, by = bx, bz = bd == 1 ? 1 : bx, n = bx * by * bz;
    const int W = bx * bw, H = by * bh, D = bz * bd;
    std::vector<uint8_t> blk((size_t)n * 16);
    int nhdr = 0, nldr = 0, nerr = 0, nvoid = 0;
    std::vector<uint16_t> one(bw * bh * bd * 4);
    for (int i = 0; i < n; i++) {
      uint8_t *b = &blk[(size_t)i * 16];
      for (;;) {
        for (int k = 0; k < 16; k += 8) { uint64_t r = rng(); memcpy(b + k, &r, 8); }
        int kind = i % 16;
        if (kind == 0 || kind == 1) {  // void extent: HDR (bit 9) or LDR, coords all ones
          uint64_t lo = 0x1FCull | (uint64_t)(kind == 0) << 9 | (bd == 1 ? 3ull << 10 | ~0ull << 12 : ~0ull << 10);
          memcpy(b, &lo, 8);
          if (kind == 0) for (int k = 8; k < 16; k += 2) { uint16_t h = (uint16_t)(rng() & 0x7bff); memcpy(b + k, &h, 2); }  // finite fp16
          nvoid++; break;
        }
        util_astc_decode(b, 16, 16, bw, bh, bd, bw, bh, bd, false, true, one.data(), bw * 8, bw * bh * 8);
        bool err = is_nan16(one[0]) && is_nan16(one[1]);
        if (kind == 2) { if (err) { nerr++; break; } continue; }  // keep 1/16 error blocks
        if (err) continue;
        if (util_astc_block_is_hdr(b, bw, bh, bd)) nhdr++; else nldr++;
        break;
      }
    }
    printf("ASTCHDR %ux%ux%u blocks generated %.0f ms\n", bw, bh, bd, ms(tc0, clk::now()));
    std::vector<uint16_t> ref((size_t)W * H * D * 4), got;
    CHECK(util_astc_decode(blk.data(), (size_t)bx * 16, (size_t)bx * by * 16, W, H, D, bw, bh, bd, false, true, ref.data(),
                           (size_t)W * 8, (size_t)W * H * 8));
    gpu_decode(g, blk, bx, by, bz, W, H, D, bd, &got);
    size_t exact = 0, nan = 0, bad = 0; char first[320] = "";
    const size_t T = (size_t)W * H * D;
    auto blk_of = [&](size_t t) { size_t x = t % W, y = (t / W) % H, z = t / W / H; return ((z / bd) * by + y / bh) * bx + x / bw; };
    for (size_t t = 0; t < T; t++) {
      // A channel matches if the bits are equal or both are NaN (astcenc quiets a signalling NaN
      // from an HDR void-extent block through float; the shader passes the payload through).
      bool e = !memcmp(&ref[t * 4], &got[t * 4], 8), nn = !e;
      for (int k = 0; k < 4; k++)
        nn = nn && (ref[t * 4 + k] == got[t * 4 + k] || (is_nan16(ref[t * 4 + k]) && is_nan16(got[t * 4 + k])));
      if (e) exact++; else if (nn) nan++; else {
        if (!bad++) {
          const uint8_t *fb = &blk[blk_of(t) * 16];
          snprintf(first, sizeof first, "first diff texel (%zu,%zu,%zu) block %zu ref %04x %04x %04x %04x got %04x %04x %04x %04x hdr=%d"
                   " bits %02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x",
                   t % W, (t / W) % H, t / W / H, blk_of(t), ref[t*4], ref[t*4+1], ref[t*4+2], ref[t*4+3],
                   got[t*4], got[t*4+1], got[t*4+2], got[t*4+3], (int)util_astc_block_is_hdr(fb, bw, bh, bd),
                   fb[15], fb[14], fb[13], fb[12], fb[11], fb[10], fb[9], fb[8], fb[7], fb[6], fb[5], fb[4], fb[3], fb[2], fb[1], fb[0]);
        }
      }
    }
    printf("ASTCHDR %ux%ux%u blocks=%d (hdr %d ldr %d void %d err %d) texels=%zu exact=%zu nan_both=%zu diff=%zu %s %s\n", bw, bh, bd, n,
           nhdr, nldr, nvoid, nerr, T, exact, nan, bad, bad ? "FAIL" : "PASS", first);
    tot += T; tot_exact += exact; tot_nan += nan; tot_bad += bad;
    // Timing on a tside x tside image of valid blocks (the kept blocks repeated).
    const bool timed2 = bd == 1 && ((bw == 4 && bh == 4) || (bw == 6 && bh == 6) || (bw == 8 && bh == 8) || (bw == 12 && bh == 12));
    const bool timed3 = bd > 1 && ((bw == 3 && bd == 3) || (bw == 4 && bh == 4 && bd == 4) || (bw == 6 && bh == 6 && bd == 6));
    if (timed2 || timed3) {
      // 2D: tside^2; 3D: (tside/16)^3 texels (128^3 at the default).
      const int ts = timed3 ? tside / 16 : tside;
      const int tbx = ts / bw, tby = ts / bh, tbz = timed3 ? ts / bd : 1, TW = tbx * bw, TH = tby * bh, TD = tbz * bd;
      const size_t nb = (size_t)tbx * tby * tbz;
      // A timing image smaller than one block (3D at a small time_side) would make a zero-sized
      // texture, i.e. GL_INVALID_VALUE (the old "gl=501" at the end of 3D runs): skip it.
      if (nb == 0) { printf("ASTCHDR time %ux%ux%u skipped: time_side %d gives no whole block\n", bw, bh, bd, tside); goto timed_done; }
      std::vector<uint8_t> big(nb * 16);
      for (size_t i = 0; i < nb; i++) memcpy(&big[i * 16], &blk[(i % n) * 16], 16);
      gpu_decode(g, big, tbx, tby, tbz, TW, TH, TD, bd, nullptr);  // warm-up
      double gbest = 1e9; for (int r = 0; r < 3; r++) gbest = std::min(gbest, gpu_decode(g, big, tbx, tby, tbz, TW, TH, TD, bd, nullptr));
      std::vector<uint16_t> cpu((size_t)TW * TH * TD * 4);
      auto t0 = clk::now();
      util_astc_decode(big.data(), (size_t)tbx * 16, (size_t)tbx * tby * 16, TW, TH, TD, bw, bh, bd, false, true, cpu.data(),
                       (size_t)TW * 8, (size_t)TW * TH * 8);
      double cms = ms(t0, clk::now());
      printf("ASTCHDR time %ux%ux%u %dx%dx%d: gpu %.1f ms (upload+decode+finish) cpu astcenc %.1f ms (1 thread)\n", bw, bh, bd, TW, TH, TD,
             gbest, cms);
    }
    timed_done:
    glDeleteProgram(g.prog); if (g.ptab) glDeleteTextures(1, &g.ptab);
  }
  printf("ASTCHDR total texels=%zu exact=%zu nan_both=%zu diff=%zu gl=%x %s\n", tot, tot_exact, tot_nan, tot_bad, glGetError(),
         tot_bad ? "FAIL" : "PASS");
  return tot_bad ? 1 : 0;
}

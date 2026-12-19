// refdec: CPU reference decode of the GPU formats Basis Universal transcodes to, using the basisu
// encoder library's unpack_block() (the same code the KTX tools use). Used by ktxvk/ktxgl to check the
// texels the GPU samples. SPDX-License-Identifier: MIT
#include "encoder/basisu_gpu_texture.h"
#include "encoder/basisu_enc.h"
#include <ktx.h>
#include <cstring>
#include <cstdint>

using namespace basisu;

static float h2f(uint16_t h) {
  uint32_t s = (h >> 15) & 1, e = (h >> 10) & 31, m = h & 1023, f;
  if (e == 0) { if (!m) f = s << 31; else { e = 127 - 15 + 1; while (!(m & 1024)) { m <<= 1; e--; } m &= 1023; f = (s << 31) | (e << 23) | (m << 13); } }
  else if (e == 31) f = (s << 31) | 0x7f800000 | (m << 13);
  else f = (s << 31) | ((e + 127 - 15) << 23) | (m << 13);
  float r; memcpy(&r, &f, 4); return r;
}

static texture_format map(int ttf) {
  switch (ttf) {
  case KTX_TTF_ETC1_RGB: return texture_format::cETC1;
  case KTX_TTF_ETC2_RGBA: return texture_format::cETC2_RGBA;
  case KTX_TTF_BC1_RGB: return texture_format::cBC1;
  case KTX_TTF_BC3_RGBA: return texture_format::cBC3;
  case KTX_TTF_BC4_R: return texture_format::cBC4;
  case KTX_TTF_BC5_RG: return texture_format::cBC5;
  case KTX_TTF_BC7_RGBA: return texture_format::cBC7;
  case KTX_TTF_ASTC_4x4_RGBA: return texture_format::cASTC_LDR_4x4;
  case KTX_TTF_ETC2_EAC_R11: return texture_format::cETC2_R11_EAC;
  case KTX_TTF_ETC2_EAC_RG11: return texture_format::cETC2_RG11_EAC;
  case KTX_TTF_ASTC_HDR_4x4_RGBA: return texture_format::cASTC_HDR_4x4;
  case KTX_TTF_ASTC_HDR_6x6_RGBA: return texture_format::cASTC_HDR_6x6;
  case KTX_TTF_BC6HU: return texture_format::cBC6HUnsigned;
  default: return texture_format::cInvalidTextureFormat;
  }
}

// Decodes level data (w x h texels) of transcode target ttf into RGBA8 (LDR) or RGBA float (HDR, out_f).
// Returns 1 on success, 0 if the format is not handled.
extern "C" int refdec_decode(int ttf, const void *data, uint32_t w, uint32_t h, int srgb, uint8_t *out8, float *outf) {
  static bool init = false; if (!init) { basisu_encoder_init(false, false); init = true; }
  const uint8_t *p = (const uint8_t *)data;
  if (ttf == KTX_TTF_RGBA32) { memcpy(out8, p, (size_t)w * h * 4); return 1; }
  if (ttf == KTX_TTF_RGB565 || ttf == KTX_TTF_BGR565 || ttf == KTX_TTF_RGBA4444) {
    for (size_t i = 0; i < (size_t)w * h; i++) {
      uint16_t v = (uint16_t)(p[i * 2] | (p[i * 2 + 1] << 8)); uint8_t *o = out8 + i * 4;
      if (ttf == KTX_TTF_RGBA4444) { o[0] = (v >> 12) * 17; o[1] = ((v >> 8) & 15) * 17; o[2] = ((v >> 4) & 15) * 17; o[3] = (v & 15) * 17; }
      else { uint8_t a = (v >> 11) & 31, b = (v >> 5) & 63, c = v & 31;
        uint8_t r = (a << 3) | (a >> 2), g = (b << 2) | (b >> 4), bl = (c << 3) | (c >> 2);
        if (ttf == KTX_TTF_RGB565) { o[0] = r; o[1] = g; o[2] = bl; } else { o[0] = bl; o[1] = g; o[2] = r; } o[3] = 255; }
    }
    return 1;
  }
  if (ttf == KTX_TTF_RGBA_HALF) {
    for (size_t i = 0; i < (size_t)w * h * 4; i++) { uint16_t hv = (uint16_t)(p[i * 2] | (p[i * 2 + 1] << 8)); outf[i] = h2f(hv); }
    return 1;
  }
  texture_format f = map(ttf); if (f == texture_format::cInvalidTextureFormat) return 0;
  uint32_t bw = get_block_width(f), bh = get_block_height(f), bs = get_qwords_per_block(f) * 8;
  uint32_t nbx = (w + bw - 1) / bw, nby = (h + bh - 1) / bh;
  bool hdr = f == texture_format::cASTC_HDR_4x4 || f == texture_format::cASTC_HDR_6x6 || f == texture_format::cBC6HUnsigned;
  color_rgba px[12 * 12]; vec4F pf[12 * 12];
  for (uint32_t by = 0; by < nby; by++)
    for (uint32_t bx = 0; bx < nbx; bx++) {
      const void *blk = p + ((size_t)by * nbx + bx) * bs;
      if (hdr) { if (!unpack_block_hdr(f, blk, pf)) return 0; }
      else {
        for (auto &c : px) c.set(0, 0, 0, 255);
        if (!unpack_block(f, blk, px, srgb != 0)) return 0;
      }
      for (uint32_t y = 0; y < bh; y++) for (uint32_t x = 0; x < bw; x++) {
        uint32_t X = bx * bw + x, Y = by * bh + y; if (X >= w || Y >= h) continue;
        size_t o = ((size_t)Y * w + X) * 4;
        if (hdr) for (int c = 0; c < 4; c++) outf[o + c] = pf[y * bw + x][c];
        else for (int c = 0; c < 4; c++) out8[o + c] = px[y * bw + x][c];
      }
    }
  return 1;
}

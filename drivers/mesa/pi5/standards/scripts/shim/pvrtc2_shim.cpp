// Shim: the PVRTC2 per-texel logic of st_vendor_tc.cpp's GLSL (pvrtc2_ref.inc, written from the Khronos Data
// Format Specification PVRTC chapter) against two independent references:
//  A) 4bpp, random words: RCompress (MIT, written from the same spec) with its hard-transition modes on. The
//     reference switches reproduce RCompress's documented deviations (punch-through keeps the RGB blend, local
//     palette mixes in every column of row 0); bit-exact required.
//  B) 2bpp, random colours and H, every word in 1bpp modulation (M=0): RCompress again (its interpolated 2bpp
//     modulation is not PowerVR-exact, its README says so). Switch: H read from the 4bpp-spaced word. Bit-exact.
//  C) 2bpp interpolated modulation: PowerVR SDK PVRTC1 2bpp decoder with every word carrying the same colour
//     word (H=0, Op=0); border texels skipped (PVRTC1 wraps their modulation neighbours, PVRTC2 clamps); RGB
//     bit-exact (B's alpha pad differs by spec).
//  D) spec mode (no switches) vs RCompress: count of differing texels, for the record.
// Prints PVRTC2_SHIM A=n/m B=n/m C=n/m.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <algorithm>
extern "C" {
#include "pvrtc.h"
int pvrtc_decode_ex(pvrtc_format fmt, const uint8_t *data, unsigned width, unsigned height, uint8_t *rgba, unsigned flags);
}
namespace pvr { uint32_t PVRTDecompressPVRTC(const void*, uint32_t, uint32_t, uint32_t, uint8_t*); }
typedef uint32_t uint;
struct iv4 { int r, g, b, a; };
static iv4 add(iv4 x, iv4 y) { return {x.r+y.r,x.g+y.g,x.b+y.b,x.a+y.a}; }
static iv4 sub(iv4 x, iv4 y) { return {x.r-y.r,x.g-y.g,x.b-y.b,x.a-y.a}; }
static iv4 mul(int k, iv4 x) { return {k*x.r,k*x.g,k*x.b,k*x.a}; }
struct uv2 { uint x, y; };
static const int rep[4] = {0,3,5,8};
#include "pvrtc2_ref.inc"
static uint rnd() { return (uint(rand()) << 16) ^ uint(rand()) ^ (uint(rand()) << 30); }
static void sw(bool on) { SW_RC_H2 = SW_PUNCH_BLEND = SW_COLLAPSE2 = SW_RC_PALETTE = on; }
int main() {
  srand(5);
  const unsigned sizes[][2] = {{8,8},{16,16},{24,12},{40,20},{64,32},{13,9},{100,52},{17,30}};
  int A = 0, An = 0, B = 0, Bn = 0, C = 0, Cn = 0; long dd = 0, dn = 0;
  for (int test = 0; test < 2; test++) for (auto &s : sizes) for (int r = 0; r < 10; r++) {
    unsigned w = s[0], h = s[1]; V2BPP2 = test; unsigned wd = test ? 8 : 4;
    V2XW = (w + wd - 1) / wd; V2YW = (h + 3) / 4;
    if (V2XW < 2 || V2YW < 2) continue;  /* RCompress pads to a 2x2 word grid; GL PVRTC2 does not */
    std::vector<uint> buf(4 + 2 * V2XW * V2YW);
    for (auto &v : buf) v = rnd();
    if (test) for (uint i = 0; i < V2XW * V2YW; i++) buf[4 + 2*i + 1] &= ~1u;  /* M=0 */
    v2d = buf.data();
    std::vector<uint8_t> rc(w * h * 4);
    pvrtc_decode_ex(test ? PVRTC_FORMAT_2_2BPP : PVRTC_FORMAT_2_4BPP, (const uint8_t *)(buf.data() + 4), w, h, rc.data(), PVRTC_DECODE_HARD_TRANSITIONS);
    sw(true); int bad = 0;
    for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++) {
      iv4 c = pvrtc2(x, y); const uint8_t *p = &rc[(y*w+x)*4];
      if (c.r != p[0] || c.g != p[1] || c.b != p[2] || c.a != p[3]) { if (!bad) printf("diff test%c %ux%u at %u,%u got %d %d %d %d rc %d %d %d %d\n", 'A'+test, w, h, x, y, c.r,c.g,c.b,c.a,p[0],p[1],p[2],p[3]); bad++; }
    }
    if (test) { Bn++; B += !bad; } else { An++; A += !bad; }
    sw(false);
    for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++) {
      iv4 c = pvrtc2(x, y); const uint8_t *p = &rc[(y*w+x)*4]; dn++;
      dd += (c.r != p[0] || c.g != p[1] || c.b != p[2] || c.a != p[3]);
    }
  }
  /* C: power-of-two 2bpp, PVRTC1 Morton layout for PowerVR, linear for ours, same colour word everywhere. */
  sw(false); V2BPP2 = 1;
  const unsigned ps[][2] = {{16,8},{16,16},{32,16},{64,32},{32,64}};
  for (auto &s : ps) for (int r = 0; r < 12; r++) {
    unsigned w = s[0], h = s[1]; V2XW = w / 8; V2YW = h / 4;
    uint cw = rnd() & ~0x80008000u;  /* Op=0, H=0 */
    std::vector<uint> lin(4 + 2 * V2XW * V2YW), mor(2 * V2XW * V2YW);
    for (uint y = 0; y < V2YW; y++) for (uint x = 0; x < V2XW; x++) {
      uint m = rnd(), c = (cw & ~1u) | (rnd() & 1u);  /* per-word M random, colour shared */
      lin[4 + 2*(y*V2XW + x)] = m; lin[4 + 2*(y*V2XW + x) + 1] = c;
      uint minD = std::min(V2XW, V2YW), t = 0, bit = 1, shift = 0;
      for (uint q = 1; q < minD; q <<= 1) { if (y & q) t |= bit; if (x & q) t |= bit << 1; bit <<= 2; shift++; }
      t |= (((V2YW < V2XW) ? x : y) >> shift) << (2 * shift);
      mor[2*t] = m; mor[2*t + 1] = c;
    }
    v2d = lin.data();
    std::vector<uint8_t> ref(w * h * 4 + 64);
    pvr::PVRTDecompressPVRTC(mor.data(), 1, w, h, ref.data());
    int bad = 0;
    for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++) {
      if (x == 0 || y == 0 || x == w - 1 || y == h - 1) continue;  /* PVRTC1 wraps modulation neighbours, PVRTC2 clamps */
      iv4 c = pvrtc2(x, y); const uint8_t *p = &ref[(y*w+x)*4];
      if (c.r != p[0] || c.g != p[1] || c.b != p[2]) { if (!bad) printf("diff testC %ux%u at %u,%u got %d %d %d rc %d %d %d\n", w, h, x, y, c.r,c.g,c.b,p[0],p[1],p[2]); bad++; }
    }
    Cn++; C += !bad;
  }
  printf("PVRTC2_SHIM A=%d/%d B=%d/%d C=%d/%d spec_vs_rcompress_differing=%ld/%ld\n", A, An, B, Bn, C, Cn, dd, dn);
  return !(A == An && B == Bn && C == Cn);
}

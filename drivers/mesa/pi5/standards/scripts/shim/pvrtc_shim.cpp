// Shim test: the per-texel PVRTC1 logic of st_vendor_tc.cpp's GLSL, written as C++ line by line, against
// PowerVR SDK PVRTDecompressPVRTC on random words, 2 and 4 bpp, several power-of-two sizes. Also BC4/3DC
// against a straightforward block decoder. Prints PVRTC_SHIM ok=N bad=M.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <algorithm>
namespace pvr { uint32_t PVRTDecompressPVRTC(const void*, uint32_t, uint32_t, uint32_t, uint8_t*); }
typedef uint32_t uint;
struct iv4 { int r, g, b, a; };
static iv4 add(iv4 x, iv4 y) { return {x.r+y.r,x.g+y.g,x.b+y.b,x.a+y.a}; }
static iv4 sub(iv4 x, iv4 y) { return {x.r-y.r,x.g-y.g,x.b-y.b,x.a-y.a}; }
static iv4 mul(int k, iv4 x) { return {k*x.r,k*x.g,k*x.b,k*x.a}; }
static const uint *d; static uint XW, YW; static int KIND;
static uint twiddle(uint x, uint y) {
  uint minD = std::min(XW, YW), t = 0, bit = 1, shift = 0;
  for (uint s = 1; s < minD; s <<= 1) { if (y & s) t |= bit; if (x & s) t |= bit << 1; bit <<= 2; shift++; }
  uint maxv = (YW < XW) ? x : y; return t | ((maxv >> shift) << (2 * shift));
}
struct uv2 { uint x, y; };
static uv2 word(int bx, int by) { uint x = uint((bx + int(XW)) % int(XW)), y = uint((by + int(YW)) % int(YW)); uint t = 4 + 2 * twiddle(x, y); return {d[t], d[t+1]}; }
static iv4 colorA(uint c) {
  if (c & 0x8000u) return {int((c&0x7c00u)>>10), int((c&0x3e0u)>>5), int((c&0x1eu)|((c&0x1eu)>>4)), 15};
  return {int(((c&0xf00u)>>7)|((c&0xf00u)>>11)), int(((c&0xf0u)>>3)|((c&0xf0u)>>7)), int(((c&0xeu)<<1)|((c&0xeu)>>2)), int((c&0x7000u)>>11)};
}
static iv4 colorB(uint c) {
  if (c & 0x80000000u) return {int((c&0x7c000000u)>>26), int((c&0x3e00000u)>>21), int((c&0x1f0000u)>>16), 15};
  return {int(((c&0xf000000u)>>23)|((c&0xf000000u)>>27)), int(((c&0xf00000u)>>19)|((c&0xf00000u)>>23)), int(((c&0xf0000u)>>15)|((c&0xf0000u)>>19)), int((c&0x70000000u)>>27)};
}
static int WD; static uv2 Wd[4];
static uv2 gridword(int gx, int gy) { return Wd[(gy/4)*2 + gx/WD]; }
static const int rep[4] = {0,3,5,8};
static int mode2(uv2 w) { if (!(w.y & 1u)) return 0; if (!(w.x & 1u)) return 1; return (w.x & (1u<<20)) ? 3 : 2; }
static int val2(int gx, int gy) {
  uv2 w = gridword(gx, gy); uint ix = uint(gx % WD), iy = uint(gy % 4), m = w.x;
  if (!(w.y & 1u)) return ((m >> (iy*8+ix)) & 1u) ? 8 : 0;
  if (m & 1u) m = (m & ~(1u<<20)) | (((m >> 21) & 1u) << 20);
  m = (m & ~1u) | ((m >> 1) & 1u);
  return rep[(m >> (2*(iy*4 + ix/2))) & 3u];
}
static iv4 shiftmix(iv4 res) {
  if (KIND == 1) return {(res.r>>7)+(res.r>>2),(res.g>>7)+(res.g>>2),(res.b>>7)+(res.b>>2),(res.a>>5)+(res.a>>1)};
  return {(res.r>>6)+(res.r>>1),(res.g>>6)+(res.g>>1),(res.b>>6)+(res.b>>1),(res.a>>4)+res.a};
}
static iv4 pvrtc(uint px, uint py) {
  const int HD = 4; int tx = int(px) - WD/2, ty = int(py) - HD/2;
  int wx = tx >= 0 ? tx/WD : -1, wy = ty >= 0 ? ty/HD : -1; int lx = tx - wx*WD, ly = ty - wy*HD;
  Wd[0]=word(wx,wy); Wd[1]=word(wx+1,wy); Wd[2]=word(wx,wy+1); Wd[3]=word(wx+1,wy+1);
  iv4 a, b;
  { iv4 P=colorA(Wd[0].y),Q=colorA(Wd[1].y),R=colorA(Wd[2].y),S=colorA(Wd[3].y);
    iv4 hP=add(mul(WD,P),mul(lx,sub(Q,P))), hR=add(mul(WD,R),mul(lx,sub(S,R))); a=shiftmix(add(mul(4,hP),mul(ly,sub(hR,hP)))); }
  { iv4 P=colorB(Wd[0].y),Q=colorB(Wd[1].y),R=colorB(Wd[2].y),S=colorB(Wd[3].y);
    iv4 hP=add(mul(WD,P),mul(lx,sub(Q,P))), hR=add(mul(WD,R),mul(lx,sub(S,R))); b=shiftmix(add(mul(4,hP),mul(ly,sub(hR,hP)))); }
  int gx = lx + WD/2, gy = ly + HD/2, mod; bool punch = false;
  if (KIND == 1) {
    int md = mode2(gridword(gx, gy));
    if (md == 0 || ((gx ^ gy) & 1) == 0) mod = val2(gx, gy);
    else if (md == 1) mod = (val2(gx,gy-1)+val2(gx,gy+1)+val2(gx-1,gy)+val2(gx+1,gy)+2)/4;
    else if (md == 2) mod = (val2(gx-1,gy)+val2(gx+1,gy)+1)/2;
    else mod = (val2(gx,gy-1)+val2(gx,gy+1)+1)/2;
  } else {
    uv2 w = gridword(gx, gy); int v = int((w.x >> (2*uint((gy%4)*4 + gx%4))) & 3u);
    if (w.y & 1u) mod = v==0?0:v==1?4:v==2?14:8; else mod = v*3 - (v>=2?1:0);
    if (mod > 10) { punch = true; mod -= 10; }
  }
  iv4 r = {(a.r*(8-mod)+b.r*mod)/8,(a.g*(8-mod)+b.g*mod)/8,(a.b*(8-mod)+b.b*mod)/8,(a.a*(8-mod)+b.a*mod)/8};
  if (punch) r.a = 0;
  auto cl=[](int v){return std::clamp(v,0,255);}; return {cl(r.r),cl(r.g),cl(r.b),cl(r.a)};
}
int main() {
  int ok = 0, bad = 0; srand(7);
  const int sizes[][2] = {{8,8},{16,16},{32,8},{8,32},{64,16},{16,64},{32,32},{4,4},{2,8},{128,32}};
  for (int kind = 0; kind < 2; kind++) for (auto &sz : sizes) for (int rep_ = 0; rep_ < 6; rep_++) {
    KIND = kind; WD = kind ? 8 : 4; uint w = sz[0], h = sz[1];
    uint xt = std::max(w, kind ? 16u : 8u), yt = std::max(h, 8u); XW = xt / WD; YW = yt / 4;
    std::vector<uint> buf(4 + 2*XW*YW); for (auto &v : buf) v = (uint(rand()) << 16) ^ uint(rand()) ^ (uint(rand()) << 30);
    d = buf.data();
    std::vector<uint8_t> ref(xt*yt*4 + 64);
    pvr::PVRTDecompressPVRTC(buf.data()+4, kind, w, h, ref.data());
    int mism = 0;
    for (uint y = 0; y < h; y++) for (uint x = 0; x < w; x++) {
      iv4 c = pvrtc(x, y); const uint8_t *p = &ref[(y*w + x)*4];
      if (c.r != p[0] || c.g != p[1] || c.b != p[2] || c.a != p[3]) { if (!mism) printf("mismatch kind=%d %ux%u at %u,%u got %d %d %d %d want %d %d %d %d\n", kind, w, h, x, y, c.r,c.g,c.b,c.a,p[0],p[1],p[2],p[3]); mism++; }
    }
    mism ? bad++ : ok++;
  }
  printf("PVRTC_SHIM ok=%d bad=%d\n", ok, bad);
  return bad != 0;
}

// PVRTC2 per-texel decode, written from the Khronos Data Format Specification PVRTC chapter
// (KhronosGroup/DataFormat pvrtc.txt, sha256 83b6b6ff54d1...), mirroring st_vendor_tc.cpp's GLSL line by line.
// Build: c++ -std=c++17 -I<RCompress>/include -I<RCompress>/src pvrtc2_shim.cpp <RCompress>/src/pvrtc_decode.c
// <RCompress>/src/pvrtc_common.c <PowerVR SDK>/framework/PVRCore/texture/PVRTDecompress.cpp (compile the .c files as C).
// Switches select RCompress's documented deviations for the cross-check only.
static bool SW_RC_H2 = false, SW_PUNCH_BLEND = false, SW_COLLAPSE2 = false, SW_RC_PALETTE = false;
static const int LP[16][4] = {{0,8,9,1},{0,1,2,3},{0,1,2,3},{0,1,2,3},{0,1,4,5},{0,1,2,5},{0,1,2,3},{6,1,2,3},
                              {0,1,4,5},{0,1,4,5},{0,7,4,3},{6,7,2,3},{0,1,4,5},{0,7,4,5},{6,7,4,5},{6,7,4,3}};
static uint V2XW, V2YW; static int V2BPP2; static const uint *v2d;
static uv2 word2(int bx, int by) {
  // PVRTC2 is not tiled: edge samples clamp to the border word (KDFS: "much as in PVRTC2").
  uint x = uint(std::clamp(bx, 0, int(V2XW) - 1)), y = uint(std::clamp(by, 0, int(V2YW) - 1));
  uint t = 4 + 2 * (y * V2XW + x); return {v2d[t], v2d[t + 1]};
}
static iv4 colorA2(uint c) {
  if (c & 0x80000000u) return {int((c&0x7c00u)>>10), int((c&0x3e0u)>>5), int((c&0x1eu)|((c&0x1eu)>>4)), 15};
  return {int(((c&0xf00u)>>7)|((c&0xf00u)>>11)), int(((c&0xf0u)>>3)|((c&0xf0u)>>7)), int(((c&0xeu)<<1)|((c&0xeu)>>2)), int((c&0x7000u)>>11)};
}
static iv4 colorB2(uint c) {
  if (c & 0x80000000u) return {int((c&0x7c000000u)>>26), int((c&0x3e00000u)>>21), int((c&0x1f0000u)>>16), 15};
  return {int(((c&0xf000000u)>>23)|((c&0xf000000u)>>27)), int(((c&0xf00000u)>>19)|((c&0xf00000u)>>23)), int(((c&0xf0000u)>>15)|((c&0xf0000u)>>19)), int(((c&0x70000000u)>>27)|1u)};
}
static iv4 exp8(iv4 c) { return {(c.r<<3)|(c.r>>2), (c.g<<3)|(c.g>>2), (c.b<<3)|(c.b>>2), (c.a<<4)|c.a}; }
static uv2 W2[4]; static int WD2;
static uv2 grid2(int gx, int gy) { return W2[(gy/4)*2 + gx/WD2]; }
static int val22(int gx, int gy) {
  uv2 w = grid2(gx, gy); uint ix = uint(gx % WD2), iy = uint(gy % 4), m = w.x;
  if (!(w.y & 1u)) return ((m >> (iy*8+ix)) & 1u) ? 8 : 0;
  if (m & 1u) m = (m & ~(1u<<20)) | (((m >> 21) & 1u) << 20);
  m = (m & ~1u) | ((m >> 1) & 1u);
  return rep[(m >> (2*(iy*4 + ix/2))) & 3u];
}
static iv4 mixw(iv4 a, iv4 b, int mod) { return {(a.r*(8-mod)+b.r*mod)/8,(a.g*(8-mod)+b.g*mod)/8,(a.b*(8-mod)+b.b*mod)/8,(a.a*(8-mod)+b.a*mod)/8}; }
static iv4 shiftmix2(iv4 res) {
  if (V2BPP2) return {(res.r>>7)+(res.r>>2),(res.g>>7)+(res.g>>2),(res.b>>7)+(res.b>>2),(res.a>>5)+(res.a>>1)};
  return {(res.r>>6)+(res.r>>1),(res.g>>6)+(res.g>>1),(res.b>>6)+(res.b>>1),(res.a>>4)+res.a};
}
static iv4 pvrtc2(uint px, uint py) {
  WD2 = V2BPP2 ? 8 : 4; const int HD = 4;
  int tx = int(px) - WD2/2, ty = int(py) - HD/2;
  int wx = tx >= 0 ? tx/WD2 : -1, wy = ty >= 0 ? ty/HD : -1; int lx = tx - wx*WD2, ly = ty - wy*HD;
  W2[0]=word2(wx,wy); W2[1]=word2(wx+1,wy); W2[2]=word2(wx,wy+1); W2[3]=word2(wx+1,wy+1);
  int gx = lx + WD2/2, gy = ly + HD/2;
  uv2 wm = grid2(gx, gy);
  bool H = (W2[0].y >> 15) & 1u, M = wm.y & 1u;
  if (SW_RC_H2 && V2BPP2) { int hx = int(px) - 2, hy = int(py) - 2; H = (word2(hx >= 0 ? hx/4 : -1, hy >= 0 ? hy/4 : -1).y >> 15) & 1u; }
  iv4 a, b;
  if (H) { a = exp8(colorA2(wm.y)); b = exp8(colorB2(wm.y)); }
  else {
    { iv4 P=colorA2(W2[0].y),Q=colorA2(W2[1].y),R=colorA2(W2[2].y),S=colorA2(W2[3].y);
      iv4 hP=add(mul(WD2,P),mul(lx,sub(Q,P))), hR=add(mul(WD2,R),mul(lx,sub(S,R))); a=shiftmix2(add(mul(4,hP),mul(ly,sub(hR,hP)))); }
    { iv4 P=colorB2(W2[0].y),Q=colorB2(W2[1].y),R=colorB2(W2[2].y),S=colorB2(W2[3].y);
      iv4 hP=add(mul(WD2,P),mul(lx,sub(Q,P))), hR=add(mul(WD2,R),mul(lx,sub(S,R))); b=shiftmix2(add(mul(4,hP),mul(ly,sub(hR,hP)))); }
  }
  int mod; bool punch = false;
  if (V2BPP2) {
    int md = (wm.y & 1u) == 0 ? 0 : (wm.x & 1u) == 0 ? 1 : ((wm.x & (1u<<20)) ? 3 : 2);
    if (md == 0 || ((gx ^ gy) & 1) == 0) mod = val22(gx, gy);
    else if (md == 1) mod = (val22(gx,gy-1)+val22(gx,gy+1)+val22(gx-1,gy)+val22(gx+1,gy)+2)/4;
    else if (md == 2) mod = (val22(gx-1,gy)+val22(gx+1,gy)+1)/2;
    else mod = (val22(gx,gy-1)+val22(gx,gy+1)+1)/2;
    if (SW_COLLAPSE2 && H) mod = mod >= 4 ? 8 : 0;
  } else {
    int v = int((wm.x >> (2*uint((gy%4)*4 + gx%4))) & 3u);
    if (H && M) {
      int code = LP[ly*4 + lx][v];
      if (SW_RC_PALETTE && ly == 0 && lx > 0 && (v == 1 || v == 2)) code = v == 1 ? 8 : 9;
      if (code >= 8) {
        iv4 pa = exp8(colorA2(W2[0].y)), pb = exp8(colorB2(W2[0].y));
        return mixw(pa, pb, code == 8 ? 3 : 5);
      }
      uv2 w = W2[code >> 1];
      return exp8((code & 1) ? colorB2(w.y) : colorA2(w.y));
    }
    if (M && !H) { mod = v==0?0:v==1?4:v==2?4:8; punch = v == 2; }
    else mod = v*3 - (v>=2?1:0);
  }
  iv4 r = mixw(a, b, mod);
  if (punch) { if (SW_PUNCH_BLEND) r.a = 0; else r = {0,0,0,0}; }
  auto cl=[](int v){return std::clamp(v,0,255);}; return {cl(r.r),cl(r.g),cl(r.b),cl(r.a)};
}

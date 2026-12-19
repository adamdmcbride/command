// Pi 5 standards lane: GPU check for IMG_texture_compression_pvrtc2 (pvrtc2.patch).
// Random PVRTC2 2/4 bpp words (all modes: bilinear, punch-through, non-interpolated, local palette) are uploaded with
// glCompressedTexImage2D (client memory, an unpack buffer, a cube face; power-of-two and NPOT sizes), read back
// through a framebuffer and compared texel for texel with a CPU reference (the shader's logic, cross-checked by the
// lane's pvrtc2 shim against RCompress and the PowerVR SDK). Block-aligned sub-images (client and unpack buffer,
// including edge-reaching NPOT rectangles) must re-decode the neighbourhood; misaligned or mismatched updates are
// refused. EXT_pvrtc_sRGB PVRTC2 tokens; TexStorage2D levels filled by rectangles. Prints ESEXT17 pass=N fail=M skip=K.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <algorithm>
typedef uint32_t uint;
struct iv4 { int r, g, b, a; };
static iv4 add(iv4 x, iv4 y) { return {x.r+y.r,x.g+y.g,x.b+y.b,x.a+y.a}; }
static iv4 sub(iv4 x, iv4 y) { return {x.r-y.r,x.g-y.g,x.b-y.b,x.a-y.a}; }
static iv4 mul(int k, iv4 x) { return {k*x.r,k*x.g,k*x.b,k*x.a}; }
struct uv2 { uint x, y; };
static const int rep[4] = {0,3,5,8};
// ---- reference: copy of scripts/shim/pvrtc2_ref.inc (switches stay off: spec behaviour) ----
// PVRTC2 per-texel decode, written from the Khronos Data Format Specification PVRTC chapter
// (KhronosGroup/DataFormat pvrtc.txt, sha256 83b6b6ff54d1...), mirroring st_vendor_tc.cpp's GLSL line by line.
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
// ---- end of reference ----
static int np, nf, ns;
static void res(const char *n, bool ok, const char *d) { printf("%s %s %s\n", ok ? "PASS" : "FAIL", n, d); ok ? np++ : nf++; }
static bool has(const char *e) { const char *s = (const char *)glGetString(GL_EXTENSIONS); return s && strstr(s, e); }
static GLuint fbo;
static const GLenum fmts[2] = {0x9138 /* 4 bpp */, 0x9137 /* 2 bpp */};
static uint bwof(int f) { return f ? 8 : 4; }
static uint size_of(int f, uint w, uint h) { return ((w + bwof(f) - 1) / bwof(f)) * ((h + 3) / 4) * 8; }
static uint rnd() { return (uint(rand()) << 16) ^ uint(rand()) ^ (uint(rand()) << 30); }
static void expect(int f, const std::vector<uint> &words, uint w, uint h, std::vector<uint8_t> &out) {
  out.assign(w * h * 4, 0);
  V2BPP2 = f; V2XW = (w + bwof(f) - 1) / bwof(f); V2YW = (h + 3) / 4;
  std::vector<uint> buf(4 + words.size()); std::copy(words.begin(), words.end(), buf.begin() + 4); v2d = buf.data();
  for (uint y = 0; y < h; y++) for (uint x = 0; x < w; x++) {
    iv4 c = pvrtc2(x, y); uint8_t *p = &out[(y * w + x) * 4];
    p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = c.a;
  }
}
static int compare(GLuint tex, GLenum target, uint w, uint h, const std::vector<uint8_t> &want) {
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, target, tex, 0);
  std::vector<uint8_t> got(w * h * 4); glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, got.data());
  int bad = 0; for (size_t i = 0; i < got.size(); i++) bad += got[i] != want[i];
  return bad;
}
/* Upload a sub-rectangle's blocks (client or unpack buffer) and patch them into the full word array. */
static GLenum sub(int f, std::vector<uint> &all, uint w, uint x, uint y, uint sw, uint sh, bool pbo) {
  uint bw = bwof(f), xw = (w + bw - 1) / bw, nbx = (sw + bw - 1) / bw, nby = (sh + 3) / 4;
  std::vector<uint> part(nbx * nby * 2); for (auto &v : part) v = rnd();
  for (uint j = 0; j < nby; j++) for (uint i = 0; i < nbx; i++) {
    uint dst = ((y / 4 + j) * xw + x / bw + i) * 2;
    all[dst] = part[(j * nbx + i) * 2]; all[dst + 1] = part[(j * nbx + i) * 2 + 1];
  }
  glGetError();
  if (pbo) {
    GLuint b; glGenBuffers(1, &b); glBindBuffer(GL_PIXEL_UNPACK_BUFFER, b);
    glBufferData(GL_PIXEL_UNPACK_BUFFER, part.size() * 4 + 32, nullptr, GL_STATIC_DRAW);
    glBufferSubData(GL_PIXEL_UNPACK_BUFFER, 32, part.size() * 4, part.data());
    glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, x, y, sw, sh, fmts[f], part.size() * 4, (const void *)32);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0); glDeleteBuffers(1, &b);
  } else {
    glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, x, y, sw, sh, fmts[f], part.size() * 4, part.data());
  }
  return glGetError();
}
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, (void *)EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(dpy, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  if (!has("GL_IMG_texture_compression_pvrtc2")) { printf("SKIP pvrtc2\nESEXT17 pass=0 fail=0 skip=1\n"); return 0; }
  char d[200];
  GLint n = 0; glGetIntegerv(GL_NUM_COMPRESSED_TEXTURE_FORMATS, &n);
  std::vector<GLint> list(n); glGetIntegerv(GL_COMPRESSED_TEXTURE_FORMATS, list.data());
  int listed = int(std::count(list.begin(), list.end(), 0x9137) + std::count(list.begin(), list.end(), 0x9138));
  snprintf(d, sizeof d, "listed=%d want=2", listed); res("pvrtc2_formats_listed", listed == 2, d);
  glGenFramebuffers(1, &fbo); srand(17);
  const uint sizes[][2] = {{32, 16}, {64, 64}, {13, 9}, {4, 4}, {8, 4}, {1, 1}, {100, 52}, {16, 16}};
  for (int f = 0; f < 2; f++) for (auto &sz : sizes) for (int path = 0; path < 3; path++) {
    uint w = sz[0], h = sz[1]; if (path == 2 && w != h) continue;
    uint bytes = size_of(f, w, h); std::vector<uint> words(bytes / 4);
    for (auto &v : words) v = rnd();
    std::vector<uint8_t> want; expect(f, words, w, h, want);
    GLuint tex; glGenTextures(1, &tex);
    GLenum bind = path == 2 ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D;
    GLenum target = path == 2 ? GL_TEXTURE_CUBE_MAP_POSITIVE_Z : GL_TEXTURE_2D;
    glBindTexture(bind, tex); glGetError();
    GLuint pbo = 0;
    if (path == 1) {
      glGenBuffers(1, &pbo); glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pbo);
      glBufferData(GL_PIXEL_UNPACK_BUFFER, bytes + 64, nullptr, GL_STATIC_DRAW);
      glBufferSubData(GL_PIXEL_UNPACK_BUFFER, 64, bytes, words.data());
      glCompressedTexImage2D(target, 0, fmts[f], w, h, 0, bytes, (const void *)64);
      glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    } else {
      glCompressedTexImage2D(target, 0, fmts[f], w, h, 0, bytes, words.data());
    }
    GLenum err = glGetError();
    int bad = compare(tex, target, w, h, want);
    snprintf(d, sizeof d, "fmt=0x%x %ux%u path=%s err=0x%x bad_bytes=%d/%u", fmts[f], w, h,
             path == 0 ? "client" : path == 1 ? "pbo" : "cube", err, bad, w * h * 4);
    res("pvrtc2_decode", !err && !bad, d);
    if (pbo) glDeleteBuffers(1, &pbo);
    glDeleteTextures(1, &tex);
  }
  /* Sub-images: {fmt, w, h, x, y, sw, sh, pbo} */
  const uint subs[][8] = {{0, 40, 20, 8, 4, 16, 8, 0}, {0, 40, 20, 8, 4, 16, 8, 1}, {0, 13, 9, 8, 4, 5, 5, 0},
                          {1, 40, 20, 8, 4, 16, 4, 0}, {1, 40, 20, 16, 8, 24, 12, 1}, {1, 13, 9, 8, 0, 5, 9, 0},
                          {0, 64, 64, 0, 0, 64, 64, 0}};
  for (auto &s : subs) {
    int f = int(s[0]); uint w = s[1], h = s[2];
    std::vector<uint> all(size_of(f, w, h) / 4); for (auto &v : all) v = rnd();
    GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, fmts[f], w, h, 0, all.size() * 4, all.data());
    GLenum e = sub(f, all, w, s[3], s[4], s[5], s[6], s[7]);
    std::vector<uint8_t> want; expect(f, all, w, h, want); int bad = compare(tex, GL_TEXTURE_2D, w, h, want);
    snprintf(d, sizeof d, "fmt=0x%x %ux%u rect=%u,%u %ux%u %s err=0x%x bad_bytes=%d", fmts[f], w, h, s[3], s[4], s[5], s[6],
             s[7] ? "pbo" : "client", e, bad);
    res("pvrtc2_subimage", !e && !bad, d);
    glDeleteTextures(1, &tex);
  }
  if (has("GL_EXT_pvrtc_sRGB")) {
    const GLenum sf[2] = {0x93F1 /* 4 bpp */, 0x93F0 /* 2 bpp */};
    int listed = int(std::count(list.begin(), list.end(), 0x93F0) + std::count(list.begin(), list.end(), 0x93F1));
    snprintf(d, sizeof d, "listed=%d want=2", listed); res("pvrtc2_srgb_listed", listed == 2, d);
    for (int f = 0; f < 2; f++) {
      uint w = 13, h = 9; std::vector<uint> words(size_of(f, w, h) / 4); for (auto &v : words) v = rnd();
      std::vector<uint8_t> want; expect(f, words, w, h, want);
      GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glGetError();
      glCompressedTexImage2D(GL_TEXTURE_2D, 0, sf[f], w, h, 0, words.size() * 4, words.data());
      GLenum err = glGetError(); int bad = compare(tex, GL_TEXTURE_2D, w, h, want);
      GLint enc = 0; glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING, &enc);
      snprintf(d, sizeof d, "fmt=0x%x err=0x%x bad_bytes=%d encoding=0x%x (want 0x8C40)", sf[f], err, bad, enc);
      res("pvrtc2_srgb_decode", !err && !bad && enc == GL_SRGB, d);
      /* sRGB sub-image: the 2 bpp alignment rules apply to the sRGB token too. */
      glGetError(); glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 4, 0, 8, 4, sf[f], 8, words.data());
      GLenum e = glGetError(); GLenum wante = f ? GL_INVALID_OPERATION : GL_NO_ERROR;
      snprintf(d, sizeof d, "fmt=0x%x x=4 err=0x%x want=0x%x", sf[f], e, wante); res("pvrtc2_srgb_subimage_rule", e == wante, d);
      glDeleteTextures(1, &tex);
    }
  }
  {
    /* TexStorage2D, then block rectangles: words never written are zero. */
    uint w = 40, h = 20; std::vector<uint> all(size_of(0, w, h) / 4, 0);
    GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glGetError();
    glTexStorage2D(GL_TEXTURE_2D, 1, 0x9138, w, h);
    GLenum e1 = glGetError();
    GLenum e2 = sub(0, all, w, 8, 4, 16, 8, false);
    GLenum e3 = sub(0, all, w, 36, 16, 4, 4, true);
    std::vector<uint8_t> want; expect(0, all, w, h, want); int bad = compare(tex, GL_TEXTURE_2D, w, h, want);
    snprintf(d, sizeof d, "storage_err=0x%x sub_err=0x%x,0x%x bad_bytes=%d", e1, e2, e3, bad);
    res("pvrtc2_texstorage_subimage", !e1 && !e2 && !e3 && !bad, d);
    glDeleteTextures(1, &tex);
  }
  /* Errors. */
  {
    GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex);
    std::vector<uint> words(4096); for (auto &v : words) v = rnd();
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, 0x9137, 40, 20, 0, size_of(1, 40, 20), words.data());
    struct { const char *n; GLint x, y; GLsizei w, h; GLenum f; GLsizei sz; GLenum want; } cases[] = {
      {"x_not_multiple_of_8", 4, 0, 8, 4, 0x9137, 8, GL_INVALID_OPERATION},
      {"y_not_multiple_of_4", 0, 2, 8, 4, 0x9137, 8, GL_INVALID_OPERATION},
      {"w_not_block_multiple", 0, 0, 12, 4, 0x9137, 16, GL_INVALID_OPERATION},
      {"format_mismatch", 0, 0, 8, 4, 0x9138, 16, GL_INVALID_OPERATION},
      {"image_size", 0, 0, 8, 4, 0x9137, 12, GL_INVALID_VALUE},
      {"outside", 32, 16, 16, 4, 0x9137, 16, GL_INVALID_VALUE},
    };
    for (auto &k : cases) {
      glGetError(); glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, k.x, k.y, k.w, k.h, k.f, k.sz, words.data());
      GLenum e = glGetError(); snprintf(d, sizeof d, "%s err=0x%x want=0x%x", k.n, e, k.want);
      res("pvrtc2_subimage_refused", e == k.want, d);
    }
    glGetError(); glCompressedTexImage2D(GL_TEXTURE_2D, 0, 0x9138, 16, 16, 0, size_of(0, 16, 16) + 8, words.data());
    GLenum e = glGetError(); snprintf(d, sizeof d, "err=0x%x want=0x501", e); res("pvrtc2_image_size_refused", e == GL_INVALID_VALUE, d);
    /* ES 3.2 core requires INVALID_VALUE for border != 0; the ES2-era extension text says INVALID_OPERATION. */
    glGetError(); glCompressedTexImage2D(GL_TEXTURE_2D, 0, 0x9138, 16, 16, 1, size_of(0, 16, 16), words.data());
    e = glGetError(); snprintf(d, sizeof d, "err=0x%x want=0x501|0x502", e);
    res("pvrtc2_border_refused", e == GL_INVALID_VALUE || e == GL_INVALID_OPERATION, d);
    glDeleteTextures(1, &tex);
  }
  printf("ESEXT17 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}

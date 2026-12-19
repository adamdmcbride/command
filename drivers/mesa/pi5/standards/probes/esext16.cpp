// Pi 5 standards lane: GPU check for IMG_texture_compression_pvrtc and AMD_compressed_3DC_texture (vendortc.patch).
// Random PVRTC1 (2/4 bpp, RGB/RGBA) and 3DC (X, XY) data is uploaded with glCompressedTexImage2D (client memory,
// an unpack buffer, and a cube face), read back through a framebuffer and compared texel for texel with a CPU
// reference (the shader's logic, checked bit-exact against the PowerVR SDK decoder by the lane's pvrtc shim).
// Also: the formats appear in COMPRESSED_TEXTURE_FORMATS, NPOT PVRTC and 3DC sub-images are refused, and a whole
// PVRTC reload through glCompressedTexSubImage2D decodes. EXT_pvrtc_sRGB tokens decode into sRGB levels; TexStorage2D
// of PVRTC is filled by a sub-image (3DC refused). Prints ESEXT16 pass=N fail=M skip=K.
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

static uint bc4ref(const uint *blk, uint i) {
  uint lo = blk[0], hi = blk[1]; uint64_t bits = (uint64_t(hi) << 32) | lo;
  uint a0 = lo & 0xff, a1 = (lo >> 8) & 0xff, idx = uint(bits >> (16 + 3 * i)) & 7;
  uint al[8] = {a0, a1};
  if (a0 > a1) for (uint k = 2; k < 8; k++) al[k] = ((8 - k) * a0 + (k - 1) * a1 + 3) / 7;
  else { for (uint k = 2; k < 6; k++) al[k] = ((6 - k) * a0 + (k - 1) * a1 + 2) / 5; al[6] = 0; al[7] = 255; }
  return al[idx];
}
static int np, nf, ns;
static void res(const char *n, bool ok, const char *d) { printf("%s %s %s\n", ok ? "PASS" : "FAIL", n, d); ok ? np++ : nf++; }
static bool has(const char *e) { const char *s = (const char *)glGetString(GL_EXTENSIONS); return s && strstr(s, e); }
static GLuint fbo;
/* fmt index: 0 RGB4 1 RGB2 2 RGBA4 3 RGBA2 4 3DC_X 5 3DC_XY */
static const GLenum fmts[6] = {0x8C00, 0x8C01, 0x8C02, 0x8C03, 0x87F9, 0x87FA};
static uint size_of(int f, uint w, uint h) {
  if (f == 0 || f == 2) return (std::max(w, 8u) * std::max(h, 8u) * 4 + 7) / 8;
  if (f == 1 || f == 3) return (std::max(w, 16u) * std::max(h, 8u) * 2 + 7) / 8;
  return ((w + 3) / 4) * ((h + 3) / 4) * (f == 4 ? 8 : 16);
}
static void expect(int f, const std::vector<uint> &words, uint w, uint h, std::vector<uint8_t> &out) {
  out.assign(w * h * 4, 0);
  if (f < 4) {
    KIND = (f == 1 || f == 3); WD = KIND ? 8 : 4;
    uint xt = std::max(w, KIND ? 16u : 8u), yt = std::max(h, 8u); XW = xt / WD; YW = yt / 4;
    std::vector<uint> buf(4 + words.size()); std::copy(words.begin(), words.end(), buf.begin() + 4); d = buf.data();
    for (uint y = 0; y < h; y++) for (uint x = 0; x < w; x++) {
      iv4 c = pvrtc(x, y); uint8_t *p = &out[(y * w + x) * 4];
      p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = f < 2 ? 255 : c.a;
    }
  } else {
    uint bw = (w + 3) / 4;
    for (uint y = 0; y < h; y++) for (uint x = 0; x < w; x++) {
      uint b = (y / 4) * bw + x / 4, i = (y % 4) * 4 + x % 4; uint8_t *p = &out[(y * w + x) * 4];
      if (f == 4) { p[0] = bc4ref(&words[2 * b], i); }
      else { p[0] = bc4ref(&words[4 * b + 2], i); p[1] = bc4ref(&words[4 * b], i); }
      p[3] = 255;
    }
  }
}
static int compare(GLuint tex, GLenum target, uint w, uint h, const std::vector<uint8_t> &want) {
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, target, tex, 0);
  std::vector<uint8_t> got(w * h * 4); glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, got.data());
  int bad = 0; for (size_t i = 0; i < got.size(); i++) bad += got[i] != want[i];
  return bad;
}
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, (void *)EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(dpy, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  bool pv = has("GL_IMG_texture_compression_pvrtc"), dc = has("GL_AMD_compressed_3DC_texture");
  if (!pv && !dc) { printf("SKIP vendortc\nESEXT16 pass=0 fail=0 skip=1\n"); return 0; }
  GLint n = 0; glGetIntegerv(GL_NUM_COMPRESSED_TEXTURE_FORMATS, &n);
  std::vector<GLint> list(n); glGetIntegerv(GL_COMPRESSED_TEXTURE_FORMATS, list.data());
  int listed = 0; for (int f = 0; f < 6; f++) listed += std::count(list.begin(), list.end(), GLint(fmts[f]));
  char d[200]; snprintf(d, sizeof d, "listed=%d want=%d", listed, (pv ? 4 : 0) + (dc ? 2 : 0));
  res("vendortc_formats_listed", listed == (pv ? 4 : 0) + (dc ? 2 : 0), d);
  glGenFramebuffers(1, &fbo); srand(11);
  const uint sizes[][2] = {{32, 16}, {64, 64}, {8, 8}, {4, 4}};
  for (int f = 0; f < 6; f++) {
    if ((f < 4 && !pv) || (f >= 4 && !dc)) continue;
    for (auto &sz : sizes) for (int path = 0; path < 3; path++) {
      uint w = sz[0], h = sz[1]; if (path == 2 && w != h) continue;
      uint bytes = size_of(f, w, h); std::vector<uint> words((bytes + 3) / 4);
      for (auto &v : words) v = (uint(rand()) << 16) ^ uint(rand()) ^ (uint(rand()) << 30);
      std::vector<uint8_t> want; expect(f, words, w, h, want);
      GLuint tex; glGenTextures(1, &tex);
      GLenum bind = path == 2 ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D;
      GLenum target = path == 2 ? GL_TEXTURE_CUBE_MAP_NEGATIVE_Y : GL_TEXTURE_2D;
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
      res("vendortc_decode", !err && !bad, d);
      if (pbo) glDeleteBuffers(1, &pbo);
      glDeleteTextures(1, &tex);
    }
  }
  if (pv) {
    GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex);
    std::vector<uint> words(64); for (auto &v : words) v = rand();
    glGetError(); glCompressedTexImage2D(GL_TEXTURE_2D, 0, 0x8C02, 24, 16, 0, size_of(2, 24, 16), words.data());
    GLenum e = glGetError(); snprintf(d, sizeof d, "err=0x%x (want 0x501)", e);
    res("pvrtc_npot_refused", e == GL_INVALID_VALUE, d);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, 0x8C02, 16, 16, 0, size_of(2, 16, 16), words.data());
    for (auto &v : words) v = (uint(rand()) << 16) ^ uint(rand());
    glGetError(); glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 16, 16, 0x8C02, size_of(2, 16, 16), words.data());
    e = glGetError();
    std::vector<uint> part(words.begin(), words.begin() + size_of(2, 16, 16) / 4);
    std::vector<uint8_t> want; expect(2, part, 16, 16, want); int bad = compare(tex, GL_TEXTURE_2D, 16, 16, want);
    snprintf(d, sizeof d, "err=0x%x bad_bytes=%d", e, bad);
    res("pvrtc_whole_reload", !e && !bad, d);
    glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 8, 8, 0x8C02, size_of(2, 8, 8), words.data());
    e = glGetError(); snprintf(d, sizeof d, "err=0x%x (want 0x502)", e);
    res("pvrtc_partial_refused", e == GL_INVALID_OPERATION, d);
    glDeleteTextures(1, &tex);
  }
  if (pv && has("GL_EXT_pvrtc_sRGB")) {
    /* sRGB tokens in fmt-index order: RGB 4 bpp, RGB 2 bpp, RGBA 4 bpp, RGBA 2 bpp. The level is SRGB8_ALPHA8 holding
     * the same decoded bytes; read-back returns them unconverted, sampling linearises. */
    const GLenum sf[4] = {0x8A55, 0x8A54, 0x8A57, 0x8A56};
    int listed = 0; for (int f = 0; f < 4; f++) listed += std::count(list.begin(), list.end(), GLint(sf[f]));
    snprintf(d, sizeof d, "listed=%d want=4", listed); res("pvrtc_srgb_listed", listed == 4, d);
    for (int f = 0; f < 4; f++) {
      uint w = 32, h = 32, bytes = size_of(f, w, h); std::vector<uint> words(bytes / 4);
      for (auto &v : words) v = (uint(rand()) << 16) ^ uint(rand()) ^ (uint(rand()) << 30);
      std::vector<uint8_t> want; expect(f, words, w, h, want);
      GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glGetError();
      glCompressedTexImage2D(GL_TEXTURE_2D, 0, sf[f], w, h, 0, bytes, words.data());
      GLenum err = glGetError(); int bad = compare(tex, GL_TEXTURE_2D, w, h, want);
      GLint enc = 0; glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING, &enc);
      snprintf(d, sizeof d, "fmt=0x%x err=0x%x bad_bytes=%d encoding=0x%x (want 0x8C40)", sf[f], err, bad, enc);
      res("pvrtc_srgb_decode", !err && !bad && enc == GL_SRGB, d);
      glDeleteTextures(1, &tex);
    }
  }
  if (pv) {
    /* TexStorage2D with a PVRTC format, filled by a whole-level CompressedTexSubImage2D. */
    GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glGetError();
    glTexStorage2D(GL_TEXTURE_2D, 2, 0x8C02, 32, 32);
    GLenum e1 = glGetError();
    std::vector<uint> words(size_of(2, 32, 32) / 4); for (auto &v : words) v = (uint(rand()) << 16) ^ uint(rand());
    glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 32, 32, 0x8C02, size_of(2, 32, 32), words.data());
    GLenum e2 = glGetError(); GLint imm = 0; glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_IMMUTABLE_FORMAT, &imm);
    std::vector<uint8_t> want; expect(2, words, 32, 32, want); int bad = compare(tex, GL_TEXTURE_2D, 32, 32, want);
    snprintf(d, sizeof d, "storage_err=0x%x sub_err=0x%x immutable=%d bad_bytes=%d", e1, e2, imm, bad);
    res("pvrtc_texstorage", !e1 && !e2 && imm && !bad, d);
    glDeleteTextures(1, &tex);
    glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glGetError();
    glTexStorage2D(GL_TEXTURE_2D, 1, 0x8C02, 24, 16);
    e1 = glGetError(); snprintf(d, sizeof d, "err=0x%x (want 0x501)", e1);
    res("pvrtc_texstorage_npot_refused", e1 == GL_INVALID_VALUE, d);
    glDeleteTextures(1, &tex);
    if (dc) {
      glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glGetError();
      glTexStorage2D(GL_TEXTURE_2D, 1, 0x87FA, 16, 16);
      e1 = glGetError(); snprintf(d, sizeof d, "err=0x%x (want 0x500: 3DC levels could never be filled)", e1);
      res("3dc_texstorage_refused", e1 == GL_INVALID_ENUM, d);
      glDeleteTextures(1, &tex);
    }
  }
  if (dc) {
    GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex);
    std::vector<uint> words(64, 0x12345678);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, 0x87FA, 8, 8, 0, 64, words.data());
    glGetError(); glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 8, 8, 0x87FA, 64, words.data());
    GLenum e = glGetError(); snprintf(d, sizeof d, "err=0x%x (want 0x502)", e);
    res("3dc_subimage_refused", e == GL_INVALID_OPERATION, d);
    glDeleteTextures(1, &tex);
  }
  printf("ESEXT16 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}

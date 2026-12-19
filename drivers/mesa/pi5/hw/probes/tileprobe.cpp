// SPDX-License-Identifier: MIT
// Pi 5 hw lane: scanout layout byte proof (coordinator question after chain J).
// Renders a pattern into an RGBA8 texture on V3D, exports it as a dma-buf
// (EGL_MESA_image_dma_buf_export), maps the raw bytes and checks, for every
// pixel, where V3D put it against layout models:
//   LINEAR (dma-buf stride), V3D UIF no-XOR / UIF XOR (Mesa v3d_tiling.c, with
//   the column height in UIF blocks scanned), HVS SAND128/SAND256 used for RGB
//   (vc4_plane.c: column of tile_width bytes, column height = H rows), and VC4
//   T-format (Mesa vc4_tiling.c t_utile_address + 4x4-pixel utiles).
// Each pixel is encoded as R=x&255 G=x>>8 B=y&255 A=y>>8 (y = framebuffer row).
// Nothing touches the display: surfaceless EGL on the render node.
// Usage: tileprobe W H [W H ...]
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <sys/mman.h>
#include <unistd.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x egl=%x\n",__LINE__,#x,glGetError(),eglGetError());exit(2);}}while(0)

static GLuint sh(GLenum t, const char *src) {
  GLuint s = glCreateShader(t); glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char m[2048]{}; glGetShaderInfoLog(s, sizeof m, nullptr, m); fprintf(stderr, "COMPILE %s\n", m); exit(3); }
  return s;
}

// Mesa src/broadcom/common/v3d_tiling.c, 32 bpp: utile 4x4, UIF block 8x8.
static uint32_t uif(uint32_t x, uint32_t y, uint32_t mb_h, bool do_xor) {
  uint32_t mb_x = x >> 3, mb_y = y >> 3, px = x & 7, py = y & 7;
  if (do_xor && ((mb_x / 4) & 1)) mb_y ^= 0x10;
  uint32_t mb_id = (mb_x / 4) * ((mb_h - 1) * 4) + mb_x + mb_y * 4;
  return mb_id * 256 + (py >= 4) * 128 + (px >= 4) * 64 + ((py & 3) * 4 + (px & 3)) * 4;
}
// HVS SAND column mode applied to 32 bpp: columns of tw bytes, column height ch rows.
static uint32_t sand(uint32_t x, uint32_t y, uint32_t tw, uint32_t ch) {
  uint32_t ppt = tw / 4;
  return (x / ppt) * ch * tw + y * tw + (x % ppt) * 4;
}
// Mesa src/gallium/drivers/vc4/vc4_tiling.c, 32 bpp: utile 4x4 px (64 B).
static uint32_t vc4t(uint32_t x, uint32_t y, uint32_t utile_stride) {
  uint32_t ux = x >> 2, uy = y >> 2;
  uint32_t tile_stride = utile_stride >> 3, tx = ux >> 3, ty = uy >> 3;
  bool odd = ty & 1;
  if (odd) tx = tile_stride - tx - 1;
  uint32_t toff = 4096 * (ty * tile_stride + tx);
  uint32_t si = (((uy >> 2) & 1) << 1) + ((ux >> 2) & 1);
  static const uint32_t om[4] = {2, 1, 3, 0}, em[4] = {0, 3, 1, 2};
  uint32_t soff = 1024 * (odd ? om[si] : em[si]);
  uint32_t uoff = 64 * ((uy & 3) * 4 + (ux & 3));  // utiles raster within a 1K subtile
  return toff + soff + uoff + ((y & 3) * 4 + (x & 3)) * 4;
}

int main(int argc, char **argv) {
  auto d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  CHECK(d && eglInitialize(d, nullptr, nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE};
  auto c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  CHECK(c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c));
  auto createImage = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
  auto query = (PFNEGLEXPORTDMABUFIMAGEQUERYMESAPROC)eglGetProcAddress("eglExportDMABUFImageQueryMESA");
  auto exportImg = (PFNEGLEXPORTDMABUFIMAGEMESAPROC)eglGetProcAddress("eglExportDMABUFImageMESA");
  CHECK(createImage && query && exportImg);
  const char *vs = "#version 310 es\nvoid main(){vec2 p=vec2(float(gl_VertexID&1),float(gl_VertexID>>1))*4.0-1.0;gl_Position=vec4(p,0,1);}\n";
  const char *fs = "#version 310 es\nprecision highp float;out vec4 o;void main(){uint x=uint(gl_FragCoord.x),y=uint(gl_FragCoord.y);"
                   "o=vec4(float(x&255u),float(x>>8),float(y&255u),float(y>>8))/255.0;}\n";
  GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, vs)); glAttachShader(p, sh(GL_FRAGMENT_SHADER, fs));
  glLinkProgram(p); glUseProgram(p);
  GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
  for (int ai = 1; ai + 1 < argc; ai += 2) {
    uint32_t W = atoi(argv[ai]), H = atoi(argv[ai + 1]);
    GLuint t, fb; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
    glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
    CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glViewport(0, 0, W, H); glDrawArrays(GL_TRIANGLES, 0, 3); glFinish();
    EGLImageKHR img = createImage(d, c, EGL_GL_TEXTURE_2D_KHR, (EGLClientBuffer)(uintptr_t)t, nullptr);
    CHECK(img != EGL_NO_IMAGE_KHR);
    int fourcc = 0, np = 0; EGLuint64KHR mod = 0; CHECK(query(d, img, &fourcc, &np, &mod));
    int fd = -1; EGLint stride = 0, off = 0; CHECK(exportImg(d, img, &fd, &stride, &off));
    off_t sz = lseek(fd, 0, SEEK_END);
    auto *m = (const uint8_t *)mmap(nullptr, sz, PROT_READ, MAP_SHARED, fd, 0);
    CHECK(m != MAP_FAILED);
    m += off;
    // Where each pixel really is: read every 32-bit word and decode it.
    std::vector<int64_t> where((size_t)W * H, -1);
    size_t valid = 0;
    for (size_t o = 0; o + 4 <= (size_t)(sz - off); o += 4) {
      uint32_t x = m[o] | m[o + 1] << 8, y = m[o + 2] | m[o + 3] << 8;
      if (x < W && y < H && where[(size_t)y * W + x] < 0) { where[(size_t)y * W + x] = o; valid++; }
    }
    printf("TILEPROBE %ux%u fourcc=%.4s mod=0x%016llx stride=%d offset=%d bo=%lld pixels_found=%zu/%u\n",
           W, H, (char *)&fourcc, (unsigned long long)mod, stride, off, (long long)sz, valid, W * H);
    auto score = [&](const char *name, std::function<uint32_t(uint32_t, uint32_t)> f) {
      size_t ok = 0;
      for (uint32_t y = 0; y < H; y++) for (uint32_t x = 0; x < W; x++) if (where[(size_t)y * W + x] == (int64_t)f(x, y)) ok++;
      printf("  %-28s %8zu/%u %s\n", name, ok, W * H, ok == (size_t)W * H ? "MATCH" : "");
      return ok;
    };
    score("LINEAR(stride)", [&](uint32_t x, uint32_t y) { return y * stride + x * 4; });
    // Rows may be stored top-down for scanout: y flipped.
    score("LINEAR(stride) y-flipped", [&](uint32_t x, uint32_t y) { return (H - 1 - y) * stride + x * 4; });
    size_t best = 0; uint32_t bh = 0; bool bx = false;
    for (uint32_t mbh = (H + 7) / 8; mbh <= (H + 7) / 8 + 64; mbh++)
      for (int xo = 0; xo < 2; xo++) {
        size_t ok = 0;
        for (uint32_t y = 0; y < H; y++) for (uint32_t x = 0; x < W; x++) if (where[(size_t)y * W + x] == (int64_t)uif(x, y, mbh, xo)) ok++;
        if (ok > best) { best = ok; bh = mbh; bx = xo; }
      }
    printf("  %-28s %8zu/%u %s (column height %u UIF blocks = %u rows, %s)\n", "UIF best", best, W * H,
           best == (size_t)W * H ? "MATCH" : "", bh, bh * 8, bx ? "XOR" : "no XOR");
    uint32_t ph = bh ? bh * 8 : H;
    for (uint32_t ch : {H, ph}) {
      std::string n1 = "SAND128 rgb ch=" + std::to_string(ch), n2 = "SAND256 rgb ch=" + std::to_string(ch);
      score(n1.c_str(), [&](uint32_t x, uint32_t y) { return sand(x, y, 128, ch); });
      score(n2.c_str(), [&](uint32_t x, uint32_t y) { return sand(x, y, 256, ch); });
    }
    uint32_t us = ((W + 3) / 4 + 7) & ~7u;
    score("VC4 T-format", [&](uint32_t x, uint32_t y) { return vc4t(x, y, us); });
    score("VC4 T-format y-flipped", [&](uint32_t x, uint32_t y) { return vc4t(x, H - 1 - y, us); });
    // UIF block column against SAND128: a UIF column is 4 blocks = 32 px = 128 B wide.
    // Count, per 128-byte SAND row segment, how many of its 32 pixels land in one 128-byte span.
    size_t rows_contig = 0, rows = 0;
    for (uint32_t y = 0; y < H; y++) for (uint32_t x0 = 0; x0 + 32 <= W; x0 += 32) {
      int64_t lo = where[(size_t)y * W + x0], hi = lo;
      for (uint32_t x = x0; x < x0 + 32; x++) { int64_t w = where[(size_t)y * W + x]; lo = w < lo ? w : lo; hi = w > hi ? w : hi; }
      rows++; if (hi - lo == 124) rows_contig++;
    }
    printf("  32-px row segments stored as 128 contiguous bytes: %zu/%zu\n", rows_contig, rows);
    munmap((void *)(m - off), sz); close(fd);
    glDeleteFramebuffers(1, &fb); glDeleteTextures(1, &t);
  }
  printf("TILEPROBE done gl=%x\n", glGetError());
  return 0;
}

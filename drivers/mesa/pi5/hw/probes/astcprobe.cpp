// SPDX-License-Identifier: MIT
// Pi 5 hw lane: ASTC probe for audit rows 12 (HDR), 14 (LDR void-extent read as red) and 15
// (decode precision). Uploads one 4x4 ASTC block through the native ASTC_4x4 format and samples
// its centre into an RGBA32F target, so the value the TMU returns is seen unrounded.
// Blocks (all void-extent, a constant colour; ASTC spec section C.2.23):
//   ldr     UNORM16 (0x4000, 0x8000, 0xC000, 0xFFFF)  want 0.25 0.5 0.75 1 (16-bit decode)
//   ldr8    UNORM16 (0x4080, 0x80C0, 0xC020, 0xFFFF)  shows the precision: 8-bit decode gives
//           k/255 of the top byte, 16-bit decode v/65535
//   hdr     FP16 (1.5, 4.0, 0.25, 1.0)                values above 1 only if the decoder does HDR;
//           an LDR-only decoder returns the error colour (magenta, 1 0 1 1)
// Each block is sampled as GL_COMPRESSED_RGBA_ASTC_4x4 and as SRGB8_ALPHA8_ASTC_4x4, and with
// TEXTURE_ASTC_DECODE_PRECISION_EXT = RGBA8 when the extension exists.
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
#ifndef GL_TEXTURE_ASTC_DECODE_PRECISION_EXT
#define GL_TEXTURE_ASTC_DECODE_PRECISION_EXT 0x8F69
#endif
static GLuint sh(GLenum t, const char *src) {
  GLuint s = glCreateShader(t); glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char m[2048]{}; glGetShaderInfoLog(s, sizeof m, nullptr, m); fprintf(stderr, "COMPILE %s\n", m); exit(3); }
  return s;
}
static void block(uint8_t *b, bool hdr, uint16_t r, uint16_t g, uint16_t bl, uint16_t a) {
  // bits 0-8 = 0x1FC, bit 9 = HDR, bits 10-11 = 1, bits 12-63 = all ones (no extent)
  uint64_t lo = 0x1FCull | (uint64_t)hdr << 9 | 3ull << 10 | (~0ull << 12);
  uint64_t hi = (uint64_t)r | (uint64_t)g << 16 | (uint64_t)bl << 32 | (uint64_t)a << 48;
  memcpy(b, &lo, 8); memcpy(b + 8, &hi, 8);
}
int main() {
  auto d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  CHECK(d && eglInitialize(d, nullptr, nullptr)); CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  auto c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  CHECK(c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c));
  const char *ext = (const char *)glGetString(GL_EXTENSIONS);
  bool hdrext = strstr(ext, "GL_KHR_texture_compression_astc_hdr"), dm = strstr(ext, "GL_EXT_texture_compression_astc_decode_mode");
  printf("ASTCPROBE astc_hdr=%d decode_mode=%d renderer=%s\n", hdrext, dm, glGetString(GL_RENDERER));
  const char *vs = "#version 320 es\nvoid main(){vec2 p=vec2(float(gl_VertexID&1),float(gl_VertexID>>1))*4.0-1.0;gl_Position=vec4(p,0,1);}\n";
  const char *fs = "#version 320 es\nprecision highp float;uniform highp sampler2D t;out vec4 o;void main(){o=textureLod(t,vec2(0.5),0.0);}\n";
  GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, vs)); glAttachShader(p, sh(GL_FRAGMENT_SHADER, fs));
  glLinkProgram(p); glUseProgram(p);
  GLuint vao, rb, fb; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
  glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA32F, 1, 1);
  glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
  glViewport(0, 0, 1, 1);
  struct B { const char *name; bool hdr; uint16_t v[4]; } blocks[] = {
    {"ldr", false, {0x4000, 0x8000, 0xC000, 0xFFFF}},
    {"ldr8", false, {0x4080, 0x80C0, 0xC020, 0xFFFF}},
    {"hdr", true, {0x3E00, 0x4400, 0x3400, 0x3C00}},
  };
  struct F { const char *name; GLenum fmt; } fmts[] = {{"RGBA", GL_COMPRESSED_RGBA_ASTC_4x4}, {"SRGB", GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4}};
  for (auto &bk : blocks) for (auto &f : fmts) for (int mode = 0; mode < (dm ? 2 : 1); mode++) {
    uint8_t data[16]; block(data, bk.hdr, bk.v[0], bk.v[1], bk.v[2], bk.v[3]);
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, f.fmt, 4, 4, 0, 16, data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    if (mode) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_ASTC_DECODE_PRECISION_EXT, GL_RGBA8);
    GLenum e = glGetError();
    float px[4] = {-9, -9, -9, -9};
    glDrawArrays(GL_TRIANGLES, 0, 3); glReadPixels(0, 0, 1, 1, GL_RGBA, GL_FLOAT, px);
    printf("ASTCPROBE block=%-4s fmt=%s decode=%s got %.6f %.6f %.6f %.6f gl=%x/%x\n", bk.name, f.name, mode ? "RGBA8" : "default",
           px[0], px[1], px[2], px[3], e, glGetError());
    glDeleteTextures(1, &t);
  }
  return 0;
}

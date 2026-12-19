// glprobe: headless OpenGL 4.6 checks with exact CPU references (EGL surfaceless, no window).
// LIBS: -ldl
// Usage: glprobe [test ...]   (no args = all). One PASS/FAIL line per test and a RESULT line.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>
#include <dlfcn.h>
#ifndef GL_SRG8_EXT
#define GL_SRG8_EXT 0x8FBE
#endif

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

typedef void (*PFN_SampleLocations)(GLuint, GLuint, GLsizei, const GLfloat *);
#define GLF(X)                                                                                     \
  X(PFNGLGETSTRINGPROC, glGetString) X(PFNGLGETSTRINGIPROC, glGetStringi)                          \
  X(PFNGLPATCHPARAMETERIPROC, glPatchParameteri) X(PFNGLDELETEVERTEXARRAYSPROC, glDeleteVertexArrays) \
  X(PFNGLUNIFORM2DVPROC, glUniform2dv) X(PFNGLUNIFORM1UIVPROC, glUniform1uiv) X(PFNGLCOMPRESSEDTEXTURESUBIMAGE2DPROC, glCompressedTextureSubImage2D) X(PFNGLTEXTURESTORAGE3DPROC, glTextureStorage3D) \
  X(PFNGLTEXTURESUBIMAGE3DPROC, glTextureSubImage3D) \
  X(PFNGLGETINTEGERVPROC, glGetIntegerv) X(PFNGLGETINTEGER64VPROC, glGetInteger64v) X(PFNGLGETINTEGERI_VPROC, glGetIntegeri_v) X(PFNGLGETFLOATVPROC, glGetFloatv) X(PFNGLCREATESHADERPROC, glCreateShader)                  \
  X(PFNGLSHADERSOURCEPROC, glShaderSource) X(PFNGLCOMPILESHADERPROC, glCompileShader)              \
  X(PFNGLGETSHADERIVPROC, glGetShaderiv) X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog)          \
  X(PFNGLCREATEPROGRAMPROC, glCreateProgram) X(PFNGLATTACHSHADERPROC, glAttachShader)              \
  X(PFNGLLINKPROGRAMPROC, glLinkProgram) X(PFNGLGETPROGRAMIVPROC, glGetProgramiv)                  \
  X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog) X(PFNGLUSEPROGRAMPROC, glUseProgram)          \
  X(PFNGLDELETEPROGRAMPROC, glDeleteProgram) X(PFNGLDELETESHADERPROC, glDeleteShader)              \
  X(PFNGLCREATEBUFFERSPROC, glCreateBuffers) X(PFNGLNAMEDBUFFERSTORAGEPROC, glNamedBufferStorage)  \
  X(PFNGLBINDBUFFERBASEPROC, glBindBufferBase) X(PFNGLGETNAMEDBUFFERSUBDATAPROC, glGetNamedBufferSubData) \
  X(PFNGLDELETEBUFFERSPROC, glDeleteBuffers) X(PFNGLDISPATCHCOMPUTEPROC, glDispatchCompute)        \
  X(PFNGLMEMORYBARRIERPROC, glMemoryBarrier) X(PFNGLFINISHPROC, glFinish)                          \
  X(PFNGLGETERRORPROC, glGetError) X(PFNGLCREATEVERTEXARRAYSPROC, glCreateVertexArrays)            \
  X(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray) X(PFNGLENABLEPROC, glEnable)                      \
  X(PFNGLDISABLEPROC, glDisable) X(PFNGLDRAWARRAYSPROC, glDrawArrays)                            \
  X(PFNGLCREATETEXTURESPROC, glCreateTextures) X(PFNGLTEXTURESTORAGE2DPROC, glTextureStorage2D)    \
  X(PFNGLPIXELSTOREIPROC, glPixelStorei) X(PFNGLTEXTUREPARAMETERIPROC, glTextureParameteri)        \
  X(PFNGLBINDTEXTUREUNITPROC, glBindTextureUnit)                                                   \
  X(PFNGLTEXTURESUBIMAGE2DPROC, glTextureSubImage2D) X(PFNGLBINDIMAGETEXTUREPROC, glBindImageTexture) \
  X(PFNGLGETTEXTUREIMAGEPROC, glGetTextureImage) X(PFNGLDELETETEXTURESPROC, glDeleteTextures)      \
  X(PFNGLCREATEFRAMEBUFFERSPROC, glCreateFramebuffers) X(PFNGLCREATERENDERBUFFERSPROC, glCreateRenderbuffers) \
  X(PFNGLNAMEDRENDERBUFFERSTORAGEPROC, glNamedRenderbufferStorage)                                 \
  X(PFNGLNAMEDFRAMEBUFFERRENDERBUFFERPROC, glNamedFramebufferRenderbuffer) X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) \
  X(PFNGLVIEWPORTPROC, glViewport) X(PFNGLNAMEDFRAMEBUFFERPARAMETERIPROC, glNamedFramebufferParameteri) \
  X(PFNGLTEXTURESTORAGE2DMULTISAMPLEPROC, glTextureStorage2DMultisample)                          \
  X(PFNGLNAMEDFRAMEBUFFERTEXTUREPROC, glNamedFramebufferTexture) X(PFNGLCHECKNAMEDFRAMEBUFFERSTATUSPROC, glCheckNamedFramebufferStatus) \
  X(PFN_SampleLocations, glNamedFramebufferSampleLocationsfvARB) X(PFNGLUNIFORM1IPROC, glUniform1i) \
  X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) X(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers)

#define DECL(T, n) static T n;
GLF(DECL)

static int failures;
// Compatibility-profile context for compat-only extensions (LATC); set up in main().
static std::function<bool()> g_use_compat, g_use_core;

static bool ext(const char *e) {
  GLint n = 0; glGetIntegerv(GL_NUM_EXTENSIONS, &n);
  for (GLint i = 0; i < n; i++) if (!std::strcmp((const char *)glGetStringi(GL_EXTENSIONS, i), e)) return true;
  return false;
}

static GLuint shader(GLenum type, const char *src) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char log[4096]; glGetShaderInfoLog(s, sizeof log, nullptr, log); std::printf("  compile: %s\n", log); return 0; }
  return s;
}
static GLuint program(std::initializer_list<std::pair<GLenum, const char *>> st) {
  GLuint p = glCreateProgram();
  for (auto &[t, src] : st) { GLuint s = shader(t, src); if (!s) return 0; glAttachShader(p, s); glDeleteShader(s); }
  glLinkProgram(p);
  GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) { char log[4096]; glGetProgramInfoLog(p, sizeof log, nullptr, log); std::printf("  link: %s\n", log); return 0; }
  return p;
}
static GLuint ssbo(size_t bytes, const void *data, GLuint bind) {
  GLuint b; glCreateBuffers(1, &b);
  glNamedBufferStorage(b, bytes, data, GL_DYNAMIC_STORAGE_BIT | GL_MAP_READ_BIT);
  glBindBufferBase(GL_SHADER_STORAGE_BUFFER, bind, b);
  return b;
}
template <class T> static std::vector<T> read(GLuint b, size_t n) {
  std::vector<T> v(n); glMemoryBarrier(GL_ALL_BARRIER_BITS); glFinish();
  glGetNamedBufferSubData(b, 0, n * sizeof(T), v.data()); return v;
}

// ---- int64 (GL_ARB_gpu_shader_int64) in a compute (scalar) and a vertex (vec4) shader --------
static const char *kInt64Body =
    "  uint64_t x = a[i], y = b[i] | 1ul; int64_t sx = int64_t(x);\n"
    "  r[6*i] = x * y; r[6*i+1] = x / y; r[6*i+2] = x % ((y >> 33) | 1ul);\n"
    "  r[6*i+3] = uint64_t(sx >> int(y & 63ul)); r[6*i+4] = x << (i & 63u);\n"
    "  r[6*i+5] = uint64_t(min(sx, int64_t(y))) ^ packUint2x32(uvec2(unpackUint2x32(x).y, 7u));\n";
static std::vector<uint64_t> int64_ref(const std::vector<uint64_t> &a, const std::vector<uint64_t> &b) {
  std::vector<uint64_t> r(a.size() * 6);
  for (size_t i = 0; i < a.size(); i++) {
    uint64_t x = a[i], y = b[i] | 1; int64_t sx = (int64_t)x;
    r[6 * i] = x * y; r[6 * i + 1] = x / y; r[6 * i + 2] = x % ((y >> 33) | 1);
    r[6 * i + 3] = (uint64_t)(sx >> (int)(y & 63)); r[6 * i + 4] = x << (i & 63);
    int64_t mn = sx < (int64_t)y ? sx : (int64_t)y;
    r[6 * i + 5] = (uint64_t)mn ^ ((uint64_t)7 << 32 | (uint32_t)(x >> 32));
  }
  return r;
}
static bool int64_run(bool vertex) {
  if (!ext("GL_ARB_gpu_shader_int64")) { std::printf("  (no GL_ARB_gpu_shader_int64)\n"); return false; }
  const int N = 1024;
  std::vector<uint64_t> a(N), b(N); uint64_t s = 0x9e3779b97f4a7c15ull;
  for (int i = 0; i < N; i++) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; a[i] = s; s ^= s << 13; s ^= s >> 7; s ^= s << 17; b[i] = s; }
  std::string head = "#version 460\n#extension GL_ARB_gpu_shader_int64 : require\n"
                     "layout(std430, binding=0) readonly buffer A { uint64_t a[]; };\n"
                     "layout(std430, binding=1) readonly buffer B { uint64_t b[]; };\n"
                     "layout(std430, binding=2) writeonly buffer R { uint64_t r[]; };\n";
  GLuint p;
  if (vertex) {
    std::string vs = head + "void main() { uint i = uint(gl_VertexID);\n" + kInt64Body + "  gl_Position = vec4(0); gl_PointSize = 1.0; }\n";
    p = program({{GL_VERTEX_SHADER, vs.c_str()}});
  } else {
    std::string cs = head + "layout(local_size_x=64) in;\nvoid main() { uint i = gl_GlobalInvocationID.x;\n" + kInt64Body + "}\n";
    p = program({{GL_COMPUTE_SHADER, cs.c_str()}});
  }
  if (!p) return false;
  GLuint A = ssbo(N * 8, a.data(), 0), B = ssbo(N * 8, b.data(), 1), R = ssbo(N * 48, nullptr, 2);
  glUseProgram(p);
  if (vertex) {
    GLuint vao; glCreateVertexArrays(1, &vao); glBindVertexArray(vao);
    glEnable(GL_RASTERIZER_DISCARD); glDrawArrays(GL_POINTS, 0, N); glDisable(GL_RASTERIZER_DISCARD);
  } else {
    glDispatchCompute(N / 64, 1, 1);
  }
  auto r = read<uint64_t>(R, N * 6), ref = int64_ref(a, b);
  int bad = 0;
  for (size_t i = 0; i < r.size(); i++) if (r[i] != ref[i]) { if (bad < 4) std::printf("  [%zu] got %016" PRIx64 " want %016" PRIx64 "\n", i, r[i], ref[i]); bad++; }
  glDeleteProgram(p); GLuint bs[3] = {A, B, R}; glDeleteBuffers(3, bs);
  return bad == 0;
}
static bool t_int64_cs() { return int64_run(false); }
static bool t_int64_vs() { return int64_run(true); }

// ---- image load/store/atomics on a 1D array image, from a vertex (vec4) and a compute shader ----
// The layer of a 1D array lives in a different coordinate slot in SIMD4x2 and SIMD8 typed messages.
static bool image1darray_run(bool vertex) {
  const int W = 64, L = 8, N = W * L;
  std::vector<uint32_t> in(N), zero(N, 0), out(N), atom(N);
  for (int l = 0; l < L; l++) for (int x = 0; x < W; x++) in[l * W + x] = x * 131u + l * 7u + 3u;
  GLuint t[3]; glCreateTextures(GL_TEXTURE_1D_ARRAY, 3, t);
  for (int i = 0; i < 3; i++) {
    glTextureStorage2D(t[i], 1, GL_R32UI, W, L);
    glTextureSubImage2D(t[i], 0, 0, 0, W, L, GL_RED_INTEGER, GL_UNSIGNED_INT, i == 0 ? in.data() : zero.data());
    glBindImageTexture(i, t[i], 0, GL_TRUE, 0, i == 0 ? GL_READ_ONLY : GL_READ_WRITE, GL_R32UI);
  }
  const char *body =
      "  ivec2 c = ivec2(int(i) % 64, int(i) / 64);\n"
      "  uint v = imageLoad(img_in, c).x;\n"
      "  imageStore(img_out, c, uvec4(v * 2u + 1u));\n"
      "  imageAtomicAdd(img_atom, c, v); imageAtomicAdd(img_atom, c, 1u);\n";
  std::string head = "#version 460\n"
                     "layout(binding=0, r32ui) readonly uniform uimage1DArray img_in;\n"
                     "layout(binding=1, r32ui) writeonly uniform uimage1DArray img_out;\n"
                     "layout(binding=2, r32ui) coherent uniform uimage1DArray img_atom;\n";
  GLuint p;
  if (vertex) {
    std::string vs = head + "void main() { uint i = uint(gl_VertexID);\n" + body + "  gl_Position = vec4(0); gl_PointSize = 1.0; }\n";
    p = program({{GL_VERTEX_SHADER, vs.c_str()}});
  } else {
    std::string cs = head + "layout(local_size_x=64) in;\nvoid main() { uint i = gl_GlobalInvocationID.x;\n" + body + "}\n";
    p = program({{GL_COMPUTE_SHADER, cs.c_str()}});
  }
  if (!p) return false;
  glUseProgram(p);
  if (vertex) {
    GLuint vao; glCreateVertexArrays(1, &vao); glBindVertexArray(vao);
    glEnable(GL_RASTERIZER_DISCARD); glDrawArrays(GL_POINTS, 0, N); glDisable(GL_RASTERIZER_DISCARD);
  } else {
    glDispatchCompute(N / 64, 1, 1);
  }
  glMemoryBarrier(GL_ALL_BARRIER_BITS); glFinish();
  glGetTextureImage(t[1], 0, GL_RED_INTEGER, GL_UNSIGNED_INT, N * 4, out.data());
  glGetTextureImage(t[2], 0, GL_RED_INTEGER, GL_UNSIGNED_INT, N * 4, atom.data());
  int bad = 0;
  for (int i = 0; i < N; i++) {
    if (out[i] != in[i] * 2 + 1 || atom[i] != in[i] + 1) {
      if (bad < 4) std::printf("  [x %d layer %d] store %u (want %u) atomic %u (want %u)\n", i % W, i / W, out[i], in[i] * 2 + 1, atom[i], in[i] + 1);
      bad++;
    }
  }
  if (bad) std::printf("  %d of %d texels wrong\n", bad, N);
  glDeleteProgram(p); glDeleteTextures(3, t);
  return bad == 0;
}
static bool t_image1darray_vs() { return image1darray_run(true); }
static bool t_image1darray_cs() { return image1darray_run(false); }


// ---- texel offsets from a vertex (vec4) and a compute (fs backend) shader: constant offsets on
// texelFetch/textureLod, runtime and constant-array offsets on gathers (gpu_shader5); coordinates
// stay 2 texels inside the edge so texelFetchOffset is never out of range (undefined) ----
static bool texoffset_run(bool vertex) {
  const int W = 32, N = 256;
  std::vector<uint32_t> tex(W * W);
  for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) tex[y * W + x] = x + 64u * y;
  GLuint t; glCreateTextures(GL_TEXTURE_2D, 1, &t);
  glTextureStorage2D(t, 1, GL_R32UI, W, W);
  glTextureSubImage2D(t, 0, 0, 0, W, W, GL_RED_INTEGER, GL_UNSIGNED_INT, tex.data());
  glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTextureParameteri(t, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glBindTextureUnit(0, t);
  const char *body =
      "  ivec2 c = ivec2(2 + int(i * 7u) % 26, 2 + int(i * 13u / 5u) % 26);\n"
      "  vec2 uv = (vec2(c) + 0.5) / 32.0;\n"
      "  ivec2 d = ivec2(int(i % 8u) - 4, int(i / 8u % 8u) - 4);\n"
      "  uint o = i * 14u;\n"
      "  r[o] = texelFetchOffset(t, c, 0, ivec2(3, -2)).x;\n"
      "  r[o+1] = textureLodOffset(t, uv, 0.0, ivec2(-1, 2)).x;\n"
      "  uvec4 g = textureGatherOffset(t, uv, d); r[o+2] = g.x; r[o+3] = g.y; r[o+4] = g.z; r[o+5] = g.w;\n"
      "  const ivec2 offs[4] = ivec2[4](ivec2(0, 0), ivec2(2, -1), ivec2(-3, 1), ivec2(1, 3));\n"
      "  uvec4 h = textureGatherOffsets(t, uv, offs); r[o+6] = h.x; r[o+7] = h.y; r[o+8] = h.z; r[o+9] = h.w;\n"
      "  uvec4 k = textureGatherOffset(t, uv, ivec2(1, -1)); r[o+10] = k.x; r[o+11] = k.y; r[o+12] = k.z; r[o+13] = k.w;\n";
  std::string head = "#version 460\n#extension GL_ARB_gpu_shader5 : require\n"
                     "layout(binding=0) uniform usampler2D t;\n"
                     "layout(std430, binding=0) writeonly buffer R { uint r[]; };\n";
  GLuint p;
  if (vertex) {
    std::string vs = head + "void main() { uint i = uint(gl_VertexID);\n" + body + "  gl_Position = vec4(0); gl_PointSize = 1.0; }\n";
    p = program({{GL_VERTEX_SHADER, vs.c_str()}});
  } else {
    std::string cs = head + "layout(local_size_x=64) in;\nvoid main() { uint i = gl_GlobalInvocationID.x;\n" + body + "}\n";
    p = program({{GL_COMPUTE_SHADER, cs.c_str()}});
  }
  if (!p) return false;
  GLuint R = ssbo(N * 14 * 4, nullptr, 0);
  glUseProgram(p);
  if (vertex) {
    GLuint vao; glCreateVertexArrays(1, &vao); glBindVertexArray(vao);
    glEnable(GL_RASTERIZER_DISCARD); glDrawArrays(GL_POINTS, 0, N); glDisable(GL_RASTERIZER_DISCARD);
  } else {
    glDispatchCompute(N / 64, 1, 1);
  }
  glMemoryBarrier(GL_ALL_BARRIER_BITS);
  auto r = read<uint32_t>(R, N * 14);
  auto T = [&](int x, int y) { x = x < 0 ? 0 : x > W - 1 ? W - 1 : x; y = y < 0 ? 0 : y > W - 1 ? W - 1 : y; return tex[y * W + x]; };
  int bad = 0;
  for (int i = 0; i < N; i++) {
    int cx = 2 + (i * 7) % 26, cy = 2 + (int)((unsigned)i * 13u / 5u) % 26, dx = i % 8 - 4, dy = i / 8 % 8 - 4;
    // gather at the texel centre: footprint (c, c+1); order (x0,y1) (x1,y1) (x1,y0) (x0,y0)
    auto gat = [&](int ox, int oy, int k) {
      int x0 = cx + ox, y0 = cy + oy;
      int xs[4] = {x0, x0 + 1, x0 + 1, x0}, ys[4] = {y0 + 1, y0 + 1, y0, y0};
      return T(xs[k], ys[k]);
    };
    const int offs[4][2] = {{0, 0}, {2, -1}, {-3, 1}, {1, 3}};
    uint32_t want[14] = {T(cx + 3, cy - 2), T(cx - 1, cy + 2), gat(dx, dy, 0), gat(dx, dy, 1), gat(dx, dy, 2), gat(dx, dy, 3),
                         gat(offs[0][0], offs[0][1], 3), gat(offs[1][0], offs[1][1], 3), gat(offs[2][0], offs[2][1], 3), gat(offs[3][0], offs[3][1], 3),
                         gat(1, -1, 0), gat(1, -1, 1), gat(1, -1, 2), gat(1, -1, 3)};
    for (int c = 0; c < 14; c++)
      if (r[i * 14 + c] != want[c]) { if (bad < 6) std::printf("  [%d] field %d got %u want %u\n", i, c, r[i * 14 + c], want[c]); bad++; }
  }
  if (bad) std::printf("  %d of %d wrong\n", bad, N * 14);
  glDeleteProgram(p); glDeleteTextures(1, &t); glDeleteBuffers(1, &R);
  return bad == 0;
}
static bool t_texoffset_vs() { return texoffset_run(true); }
static bool t_texoffset_cs() { return texoffset_run(false); }

// ---- KHR_shader_subgroup in compute: results checked against the reported subgroup layout -----
// ---- tessellation: 22 per-patch vec4 outputs read back in the TES (vec4 TES payload) ----------
// ---- 3D texture offsets in the fragment shader: implicit-LOD sample (textureOffset), sample_b (bias),
// sample_l (textureLodOffset) and textureProjOffset, one fragment per texel of slice z=5, R32UI texel = x+16y+256z ----
static bool t_tex3d_offset() {
  const int W = 16, Z = 5;
  std::vector<uint32_t> tex(W * W * W);
  for (int z = 0; z < W; z++) for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) tex[(z * W + y) * W + x] = x + 16u * y + 256u * z;
  GLuint t; glCreateTextures(GL_TEXTURE_3D, 1, &t);
  glTextureStorage3D(t, 1, GL_R32UI, W, W, W);
  glTextureSubImage3D(t, 0, 0, 0, 0, W, W, W, GL_RED_INTEGER, GL_UNSIGNED_INT, tex.data());
  glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  for (GLenum w : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R}) glTextureParameteri(t, w, GL_REPEAT);
  glBindTextureUnit(0, t);
  const int offs[6][3] = {{-8, 7, 3}, {0, 0, 3}, {0, 0, -8}, {3, 0, 0}, {0, 3, 0}, {1, 1, 1}};
  const int NF = 6 * 4;  // per offset: implicit, bias, lod, proj
  std::string fs = "#version 460\nlayout(binding=0) uniform usampler3D t;\n"
                   "layout(std430, binding=0) writeonly buffer R { uint r[]; };\nout vec4 o;\n"
                   "void main() { ivec2 c = ivec2(gl_FragCoord.xy); vec3 uv = (vec3(c, 5) + 0.5) / 16.0;\n"
                   "  uint b = uint(c.y * 16 + c.x) * 24u;\n";
  for (int k = 0; k < 6; k++) {
    char o[64]; std::snprintf(o, sizeof o, "ivec3(%d, %d, %d)", offs[k][0], offs[k][1], offs[k][2]);
    char line[512];
    std::snprintf(line, sizeof line,
                  "  r[b+%du] = textureOffset(t, uv, %s).x; r[b+%du] = textureOffset(t, uv, %s, 0.0).x;\n"
                  "  r[b+%du] = textureLodOffset(t, uv, 0.0, %s).x; r[b+%du] = textureProjOffset(t, vec4(uv * 2.0, 2.0), %s).x;\n",
                  k * 4, o, k * 4 + 1, o, k * 4 + 2, o, k * 4 + 3, o);
    fs += line;
  }
  fs += "  o = vec4(1); }\n";
  const char *vs = "#version 460\nvoid main(){ vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));"
                   " gl_Position = vec4(p[gl_VertexID % 3], 0, 1); }";
  GLuint p = program({{GL_VERTEX_SHADER, vs}, {GL_FRAGMENT_SHADER, fs.c_str()}}); if (!p) return false;
  GLuint R = ssbo(W * W * NF * 4, nullptr, 0);
  GLuint fb, rb; glCreateFramebuffers(1, &fb); glCreateRenderbuffers(1, &rb);
  glNamedRenderbufferStorage(rb, GL_RGBA8, W, W); glNamedFramebufferRenderbuffer(fb, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
  GLint prevfb = 0; glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevfb);
  glBindFramebuffer(GL_FRAMEBUFFER, fb); glViewport(0, 0, W, W);
  GLuint vao; glCreateVertexArrays(1, &vao); glBindVertexArray(vao); glUseProgram(p);
  glDrawArrays(GL_TRIANGLES, 0, 3);
  glMemoryBarrier(GL_ALL_BARRIER_BITS);
  auto r = read<uint32_t>(R, W * W * NF);
  const char *kind[4] = {"implicit", "bias", "lod", "proj"};
  int bad = 0, badk[6][4] = {};
  for (int y = 0; y < W; y++) for (int x = 0; x < W; x++)
    for (int k = 0; k < 6; k++) {
      uint32_t want = ((x + offs[k][0]) & 15) + 16u * ((y + offs[k][1]) & 15) + 256u * ((Z + offs[k][2]) & 15);
      for (int f = 0; f < 4; f++) {
        uint32_t got = r[(y * W + x) * NF + k * 4 + f];
        if (got != want) {
          if (bad < 8) std::printf("  (%d,%d) off(%d,%d,%d) %s got (%u,%u,%u) want (%u,%u,%u)\n", x, y, offs[k][0], offs[k][1], offs[k][2], kind[f],
                                   got & 15, got >> 4 & 15, got >> 8, want & 15, want >> 4 & 15, want >> 8);
          bad++; badk[k][f]++;
        }
      }
    }
  for (int k = 0; k < 6; k++)
    std::printf("  off(%d,%d,%d) wrong: implicit %d bias %d lod %d proj %d\n", offs[k][0], offs[k][1], offs[k][2], badk[k][0], badk[k][1], badk[k][2], badk[k][3]);
  glBindFramebuffer(GL_FRAMEBUFFER, prevfb); glViewport(0, 0, 1, 1);
  glDeleteProgram(p); glDeleteTextures(1, &t); glDeleteFramebuffers(1, &fb); glDeleteBuffers(1, &R);
  return bad == 0;
}

static bool t_tess() {
  const int NP = 64, K = 22;
  const char *vs = "#version 460\nout int vid; void main() { vid = gl_VertexID; gl_Position = vec4(0); }\n";
  const char *tcs = "#version 460\nlayout(vertices=3) out; in int vid[]; out int cvid[];\n"
                    "patch out vec4 pp[22];\n"
                    "void main() { cvid[gl_InvocationID] = vid[gl_InvocationID];\n"
                    "  if (gl_InvocationID == 0) { for (int k = 0; k < 22; k++) pp[k] = vec4(gl_PrimitiveID * 100 + k, k, -k, 0.5 * k);\n"
                    "    gl_TessLevelOuter[0] = gl_TessLevelOuter[1] = gl_TessLevelOuter[2] = 1.0; gl_TessLevelInner[0] = 1.0; } }\n";
  const char *tes = "#version 460\nlayout(triangles, point_mode) in; in int cvid[]; patch in vec4 pp[22];\n"
                    "layout(std430, binding=0) buffer O { vec4 o[]; };\n"
                    "void main() { int c = gl_TessCoord.x > 0.5 ? 0 : gl_TessCoord.y > 0.5 ? 1 : 2;\n"
                    "  vec4 s = vec4(0); for (int k = 0; k < 22; k++) s += pp[k] * float(k + 1);\n"
                    "  o[gl_PrimitiveID * 3 + c] = s + vec4(cvid[c]); gl_Position = vec4(0); }\n";
  GLuint p = program({{GL_VERTEX_SHADER, vs}, {GL_TESS_CONTROL_SHADER, tcs}, {GL_TESS_EVALUATION_SHADER, tes}});
  if (!p) return false;
  std::vector<float> init(NP * 3 * 4, -1.0f);
  GLuint O = ssbo(init.size() * 4, init.data(), 0);
  GLuint vao; glCreateVertexArrays(1, &vao); glBindVertexArray(vao);
  glUseProgram(p); glPatchParameteri(GL_PATCH_VERTICES, 3);
  glEnable(GL_RASTERIZER_DISCARD); glDrawArrays(GL_PATCHES, 0, NP * 3); glDisable(GL_RASTERIZER_DISCARD);
  auto o = read<float>(O, init.size());
  int bad = 0;
  for (int pr = 0; pr < NP; pr++)
    for (int c = 0; c < 3; c++) {
      float w[4] = {0, 0, 0, 0};
      for (int k = 0; k < K; k++) { float f = k + 1; w[0] += (pr * 100 + k) * f; w[1] += k * f; w[2] += -k * f; w[3] += 0.5f * k * f; }
      for (int j = 0; j < 4; j++) {
        float want = w[j] + (pr * 3 + c), got = o[(pr * 3 + c) * 4 + j];
        if (got != want) { if (bad < 4) std::printf("  patch %d corner %d [%d] got %g want %g\n", pr, c, j, got, want); bad++; }
      }
    }
  std::printf("  %d wrong of %d\n", bad, NP * 12);
  glDeleteProgram(p); glDeleteBuffers(1, &O); glDeleteVertexArrays(1, &vao);
  return bad == 0;
}

// ---- fp64 uniform array read with a dynamic index (64-bit MOV_INDIRECT on the pushed uniforms) ----
static bool t_fp64_indirect() {
  const char *cs = "#version 460\nlayout(local_size_x=64) in;\nuniform dvec2 u[12];\n"
                   "layout(std430, binding=0) buffer O { dvec2 o[]; };\n"
                   "void main() { uint i = gl_GlobalInvocationID.x; o[i] = u[i % 12u] * 2.0lf + u[(i * 5u + 3u) % 12u]; }\n";
  GLuint p = program({{GL_COMPUTE_SHADER, cs}});
  if (!p) return false;
  /* GLPROBE_COMPILE_ONLY=1: link (and print the assembly) without running: without the HSW
   * 64-bit MOV_INDIRECT split the shader is garbage and can hang the GPU */
  if (std::getenv("GLPROBE_COMPILE_ONLY")) { std::printf("  compiled only\n"); glDeleteProgram(p); return true; }
  glUseProgram(p);
  double u[24];
  for (int k = 0; k < 24; k++) u[k] = 1.0 / 3.0 + k * 1e10 + (k & 1 ? 0.125 : -7.5);
  glUniform2dv(glGetUniformLocation(p, "u"), 12, u);
  const int N = 256;
  std::vector<double> init(N * 2, -1.0);
  GLuint O = ssbo(init.size() * 8, init.data(), 0);
  glDispatchCompute(N / 64, 1, 1);
  auto o = read<double>(O, init.size());
  int bad = 0;
  for (int i = 0; i < N; i++)
    for (int c = 0; c < 2; c++) {
      double want = u[(i % 12) * 2 + c] * 2.0 + u[((i * 5 + 3) % 12) * 2 + c], got = o[i * 2 + c];
      if (got != want) { if (bad < 4) std::printf("  [%d].%d got %.17g want %.17g\n", i, c, got, want); bad++; }
    }
  std::printf("  %d wrong of %d\n", bad, N * 2);
  glDeleteProgram(p); glDeleteBuffers(1, &O);
  return bad == 0;
}

static bool t_subgroup_cs() {
  if (!ext("GL_KHR_shader_subgroup")) { std::printf("  (no GL_KHR_shader_subgroup)\n"); return false; }
  GLint size = 0, stages = 0, feats = 0;
  glGetIntegerv(0x9532 /* SUBGROUP_SIZE_KHR */, &size);
  glGetIntegerv(0x9533 /* SUBGROUP_SUPPORTED_STAGES_KHR */, &stages);
  glGetIntegerv(0x9534 /* SUBGROUP_SUPPORTED_FEATURES_KHR */, &feats);
  std::printf("  subgroup size %d stages 0x%x features 0x%x\n", size, stages, feats);
  const char *cs =
      "#version 460\n#extension GL_KHR_shader_subgroup_basic : require\n"
      "#extension GL_KHR_shader_subgroup_vote : require\n#extension GL_KHR_shader_subgroup_arithmetic : require\n"
      "#extension GL_KHR_shader_subgroup_ballot : require\n#extension GL_KHR_shader_subgroup_shuffle : require\n"
      "#extension GL_KHR_shader_subgroup_shuffle_relative : require\n#extension GL_KHR_shader_subgroup_quad : require\n"
      "layout(local_size_x=128) in;\n"
      "layout(std430, binding=0) writeonly buffer R { uint r[]; };\n"
      "void main() { uint g = gl_GlobalInvocationID.x, v = g * 2654435761u >> 7; uint o = g * 12u;\n"
      "  r[o] = gl_SubgroupSize; r[o+1] = gl_SubgroupInvocationID; r[o+2] = gl_SubgroupID; r[o+3] = v;\n"
      "  r[o+4] = subgroupAdd(v); r[o+5] = subgroupMax(v); r[o+6] = subgroupExclusiveAdd(v);\n"
      "  uvec4 bal = subgroupBallot((v & 1u) != 0u); r[o+7] = subgroupBallotBitCount(bal);\n"
      "  r[o+8] = subgroupShuffle(v, gl_SubgroupInvocationID ^ 5u); r[o+9] = subgroupShuffleDown(v, 1u);\n"
      "  r[o+10] = subgroupQuadSwapHorizontal(v); r[o+11] = (subgroupAll(v != 0xffffffffu) ? 1u : 0u) | (subgroupBroadcastFirst(v) << 1); }\n";
  GLuint p = program({{GL_COMPUTE_SHADER, cs}});
  if (!p) return false;
  const int G = 128 * 16;
  GLuint R = ssbo(G * 12 * 4, nullptr, 0);
  glUseProgram(p); glDispatchCompute(16, 1, 1);
  auto r = read<uint32_t>(R, G * 12);
  // group invocations into subgroups by (workgroup, SubgroupID)
  int bad = 0, badf[12] = {}; unsigned sizes = 0;
  for (int wg = 0; wg < 16; wg++) {
    for (int base = 0; base < 128;) {
      const uint32_t *f = &r[(wg * 128 + base) * 12];
      uint32_t sz = f[0]; sizes |= sz;
      if (sz == 0 || sz > 128 || base + (int)sz > 128) { std::printf("  bad subgroup size %u\n", sz); return false; }
      std::vector<uint32_t> v(sz); for (uint32_t k = 0; k < sz; k++) v[k] = r[(wg * 128 + base + k) * 12 + 3];
      uint64_t sum = 0; uint32_t mx = 0, odd = 0; for (auto x : v) { sum += x; mx = x > mx ? x : mx; odd += x & 1; }
      uint32_t ex = 0;
      for (uint32_t k = 0; k < sz; k++) {
        const uint32_t *e = &r[(wg * 128 + base + k) * 12];
        uint32_t want[12] = {sz, k, f[2], v[k], (uint32_t)sum, mx, ex, odd, v[k ^ 5u],
                             k + 1 < sz ? v[k + 1] : e[9], v[k ^ 1u], 1u | (v[0] << 1)};
        ex += v[k];
        for (int c = 0; c < 12; c++) if (e[c] != want[c]) { if (bad < 6) std::printf("  wg%d inv%u field%d got %u want %u\n", wg, base + k, c, e[c], want[c]); bad++; badf[c]++; }
      }
      base += sz;
    }
  }
  if (bad) {
    static const char *fn[12] = {"size", "invocation", "subgroup_id", "value", "add", "max", "exclusive_add",
                                 "ballot_count", "shuffle^5", "shuffle_down", "quad_swap_h", "all|broadcast_first"};
    std::printf("  subgroup sizes seen (or-ed) 0x%x; wrong per field:", sizes);
    for (int c = 0; c < 12; c++) if (badf[c]) std::printf(" %s=%d", fn[c], badf[c]);
    std::printf(" (of %d)\n", G);
  }
  glDeleteProgram(p); glDeleteBuffers(1, &R);
  return bad == 0;
}

// ---- ARB_sample_locations: programmed positions reach gl_SamplePosition and coverage ---------
// 1x1 pixel, 4x MSAA.  Per-sample FS records gl_SamplePosition; a triangle covering the left
// half of the pixel must cover exactly the samples programmed with x < 0.5.
static bool t_sample_locations() {
  if (!ext("GL_ARB_sample_locations")) { std::printf("  GL_ARB_sample_locations not exposed\n"); return false; }
  const float loc[8] = {0.0625f, 0.5f, 0.9375f, 0.5f, 0.5625f, 0.1875f, 0.3125f, 0.8125f};
  GLuint tex, fb; glCreateTextures(GL_TEXTURE_2D_MULTISAMPLE, 1, &tex);
  glTextureStorage2DMultisample(tex, 4, GL_RGBA8, 1, 1, GL_TRUE);
  glCreateFramebuffers(1, &fb); glNamedFramebufferTexture(fb, GL_COLOR_ATTACHMENT0, tex, 0);
  if (glCheckNamedFramebufferStatus(fb, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { std::printf("  fbo incomplete\n"); return false; }
  glNamedFramebufferParameteri(fb, 0x9342 /* GL_FRAMEBUFFER_PROGRAMMABLE_SAMPLE_LOCATIONS_ARB */, GL_TRUE);
  glNamedFramebufferSampleLocationsfvARB(fb, 0, 4, loc);
  GLint prevfb = 0; glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevfb);
  glBindFramebuffer(GL_FRAMEBUFFER, fb); glViewport(0, 0, 1, 1);
  std::vector<float> zero(16, -1.0f); GLuint b = ssbo(zero.size() * 4, zero.data(), 0);
  std::vector<uint32_t> z2(4, 0); GLuint c = ssbo(16, z2.data(), 1);
  GLuint vao; glCreateVertexArrays(1, &vao); glBindVertexArray(vao);
  const char *vs = "#version 460\nuniform int half_;\nvoid main(){ vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));"
                   " vec2 q[3] = vec2[](vec2(-3,-3), vec2(0,-3), vec2(0,3)); gl_Position = vec4(half_ != 0 ? q[gl_VertexID] : p[gl_VertexID], 0, 1); }";
  const char *fs = "#version 460\nlayout(std430, binding=0) buffer P { vec2 pos[]; }; layout(std430, binding=1) buffer C { uint cov[]; };\n"
                   "uniform int half_; out vec4 o;\nvoid main(){ if (half_ != 0) atomicAdd(cov[gl_SampleID], 1u); else pos[gl_SampleID] = gl_SamplePosition; o = vec4(1); }";
  GLuint p = program({{GL_VERTEX_SHADER, vs}, {GL_FRAGMENT_SHADER, fs}}); if (!p) return false;
  glUseProgram(p);
  GLint uh = glGetUniformLocation(p, "half_");
  glUniform1i(uh, 0); glDrawArrays(GL_TRIANGLES, 0, 3);
  glUniform1i(uh, 1); glDrawArrays(GL_TRIANGLES, 0, 3);
  auto pos = read<float>(b, 8); auto cov = read<uint32_t>(c, 4);
  int bad = 0;
  for (int i = 0; i < 4; i++) {
    bool want_cov = loc[2 * i] < 0.5f;
    std::printf("  sample %d pos (%.4f, %.4f) want (%.4f, %.4f) covered %u want %d\n", i, pos[2 * i], pos[2 * i + 1],
                loc[2 * i], loc[2 * i + 1], cov[i], want_cov);
    if (pos[2 * i] != loc[2 * i] || pos[2 * i + 1] != loc[2 * i + 1] || (cov[i] != 0) != want_cov) bad++;
  }
  glBindFramebuffer(GL_FRAMEBUFFER, prevfb); glViewport(0, 0, 1, 1);
  glDeleteProgram(p); glDeleteBuffers(1, &b); glDeleteBuffers(1, &c); glDeleteTextures(1, &tex);
  return bad == 0;
}

// ---- ARB_fragment_shader_interlock: ordered, exclusive read-modify-write per pixel -------------
// L full-screen layers drawn in one call over a WxH target; each fragment does a non-atomic,
// order-dependent update h = h*31 + layer + 1 on an r32ui image texel.  With pixel_interlock_ordered
// every texel must equal the CPU fold in primitive order.  The same shader without the interlock
// is run as a control: it must show races, or the test proves nothing.
static bool interlock_run(bool lock, int *wrong_out) {
  const int W = 64, H = 64, L = 64;
  GLuint img; glCreateTextures(GL_TEXTURE_2D, 1, &img); glTextureStorage2D(img, 1, GL_R32UI, W, H);
  std::vector<uint32_t> zero(W * H, 0);
  glTextureSubImage2D(img, 0, 0, 0, W, H, GL_RED_INTEGER, GL_UNSIGNED_INT, zero.data());
  glBindImageTexture(0, img, 0, GL_FALSE, 0, GL_READ_WRITE, GL_R32UI);
  GLuint fb, rb; glCreateFramebuffers(1, &fb); glCreateRenderbuffers(1, &rb);
  glNamedRenderbufferStorage(rb, GL_RGBA8, W, H); glNamedFramebufferRenderbuffer(fb, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
  GLint prevfb = 0; glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevfb);
  glBindFramebuffer(GL_FRAMEBUFFER, fb); glViewport(0, 0, W, H);
  const char *vs = "#version 460\nvoid main(){ vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));"
                   " gl_Position = vec4(p[gl_VertexID % 3], 0, 1); }";
  std::string fs = std::string("#version 460\n") + (lock ? "#extension GL_ARB_fragment_shader_interlock : require\n"
                   "layout(pixel_interlock_ordered) in;\n" : "") +
                   "layout(r32ui, binding=0) coherent uniform uimage2D img; out vec4 o;\n"
                   "void main(){ ivec2 c = ivec2(gl_FragCoord.xy);\n" + (lock ? "  beginInvocationInterlockARB();\n" : "") +
                   "  uint h = imageLoad(img, c).x; h = h * 31u + uint(gl_PrimitiveID) + 1u; imageStore(img, c, uvec4(h));\n" +
                   (lock ? "  endInvocationInterlockARB();\n" : "") + "  o = vec4(1); }";
  GLuint p = program({{GL_VERTEX_SHADER, vs}, {GL_FRAGMENT_SHADER, fs.c_str()}}); if (!p) return false;
  GLuint vao; glCreateVertexArrays(1, &vao); glBindVertexArray(vao); glUseProgram(p);
  glDrawArrays(GL_TRIANGLES, 0, 3 * L);
  glMemoryBarrier(GL_ALL_BARRIER_BITS); glFinish();
  std::vector<uint32_t> out(W * H); glGetTextureImage(img, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, out.size() * 4, out.data());
  uint32_t ref = 0; for (int l = 0; l < L; l++) ref = ref * 31u + (uint32_t)l + 1u;
  int wrong = 0; for (auto v : out) wrong += v != ref;
  *wrong_out = wrong;
  glBindFramebuffer(GL_FRAMEBUFFER, prevfb); glViewport(0, 0, 1, 1);
  glDeleteProgram(p); glDeleteTextures(1, &img); glDeleteFramebuffers(1, &fb);
  return true;
}
static bool t_interlock() {
  if (!ext("GL_ARB_fragment_shader_interlock")) { std::printf("  GL_ARB_fragment_shader_interlock not exposed\n"); return false; }
  int bad_lock = -1, bad_free = -1, rounds = 8, total_lock = 0, total_free = 0;
  for (int r = 0; r < rounds; r++) {
    if (!interlock_run(true, &bad_lock) || !interlock_run(false, &bad_free)) return false;
    total_lock += bad_lock; total_free += bad_free;
  }
  std::printf("  wrong texels over %d rounds of 4096: interlocked %d, control without interlock %d\n", rounds, total_lock, total_free);
  if (total_free == 0) std::printf("  (control showed no races: ordering not demonstrated)\n");
  return total_lock == 0 && total_free > 0;
}

// ---- float atomics (NV_shader_atomic_float, INTEL_shader_atomic_float_minmax): CAS loops ------
// 4096 invocations hammer a few addresses: SSBO add of exact small values (sum is exact in fp32),
// shared and SSBO min/max of distinct values, image r32f add, and float compare-exchange.
static bool t_float_atomics() {
  if (!ext("GL_NV_shader_atomic_float") || !ext("GL_INTEL_shader_atomic_float_minmax")) {
    std::printf("  NV_shader_atomic_float %d, INTEL_shader_atomic_float_minmax %d\n",
                ext("GL_NV_shader_atomic_float"), ext("GL_INTEL_shader_atomic_float_minmax"));
    return false;
  }
  const char *cs =
      "#version 460\n#extension GL_NV_shader_atomic_float : require\n"
      "#extension GL_INTEL_shader_atomic_float_minmax : require\n"
      "layout(local_size_x=256) in;\n"
      "layout(std430, binding=0) buffer B { float sum[4]; float mn; float mx; float cas; uint casw; float smin; float smax; };\n"
      "layout(r32f, binding=0) coherent uniform image2D img;\n"
      "shared float lmin, lmax;\n"
      "void main(){ uint i = gl_GlobalInvocationID.x;\n"
      "  if (gl_LocalInvocationIndex == 0u) { lmin = 1e30; lmax = -1e30; } barrier();\n"
      "  atomicAdd(sum[i & 3u], float(i & 7u) * 0.25);\n"
      "  float v = float(int(i * 2654435761u >> 20) - 2048);\n"
      "  atomicMin(mn, v); atomicMax(mx, v); atomicMin(lmin, v); atomicMax(lmax, v);\n"
      "  imageAtomicAdd(img, ivec2(int(i & 1u), 0), 0.5);\n"
      "  // compare-exchange chain: cas counts 0,1,2,... by exchanging k -> k+1 until it wins\n"
      "  float k = 0.0; for (;;) { float o = atomicCompSwap(cas, k, k + 1.0); if (o == k) break; k = o; }\n"
      "  atomicAdd(casw, 1u);\n"
      "  barrier(); if (gl_LocalInvocationIndex == 0u) { atomicMin(smin, lmin); atomicMax(smax, lmax); } }";
  GLuint p = program({{GL_COMPUTE_SHADER, cs}}); if (!p) return false;
  const int N = 4096;
  float init[12] = {0, 0, 0, 0, 1e30f, -1e30f, 0, 0, 1e30f, -1e30f, 0, 0};
  GLuint b = ssbo(sizeof init, init, 0);
  GLuint img; glCreateTextures(GL_TEXTURE_2D, 1, &img); glTextureStorage2D(img, 1, GL_R32F, 2, 1);
  float z[2] = {0, 0}; glTextureSubImage2D(img, 0, 0, 0, 2, 1, GL_RED, GL_FLOAT, z);
  glBindImageTexture(0, img, 0, GL_FALSE, 0, GL_READ_WRITE, GL_R32F);
  glUseProgram(p); glDispatchCompute(N / 256, 1, 1);
  auto r = read<float>(b, 10);
  float im[2]; glGetTextureImage(img, 0, GL_RED, GL_FLOAT, sizeof im, im);
  float rsum[4] = {0, 0, 0, 0}, rmn = 1e30f, rmx = -1e30f;
  for (uint32_t i = 0; i < (uint32_t)N; i++) {
    rsum[i & 3] += (float)(i & 7) * 0.25f;
    float v = (float)((int)((i * 2654435761u) >> 20) - 2048);
    rmn = std::min(rmn, v); rmx = std::max(rmx, v);
  }
  int bad = 0;
  for (int j = 0; j < 4; j++) if (r[j] != rsum[j]) { bad++; std::printf("  sum[%d] %g want %g\n", j, r[j], rsum[j]); }
  if (r[4] != rmn || r[5] != rmx) { bad++; std::printf("  ssbo min/max %g %g want %g %g\n", r[4], r[5], rmn, rmx); }
  if (r[8] != rmn || r[9] != rmx) { bad++; std::printf("  shared min/max %g %g want %g %g\n", r[8], r[9], rmn, rmx); }
  if (r[6] != (float)N) { bad++; std::printf("  compare-exchange chain %g want %d\n", r[6], N); }
  if (im[0] != N / 4 || im[1] != N / 4) { bad++; std::printf("  image add %g %g want %d\n", im[0], im[1], N / 4); }
  std::printf("  sums %g %g %g %g, min %g max %g, cas %g, image %g %g\n", r[0], r[1], r[2], r[3], r[4], r[5], r[6], im[0], im[1]);
  glDeleteProgram(p); glDeleteBuffers(1, &b); glDeleteTextures(1, &img);
  return bad == 0;
}

// ---- ATI_meminfo / NVX_gpu_memory_info: the queries answer with plausible sizes -----------------
static bool t_meminfo() {
  if (!ext("GL_ATI_meminfo") || !ext("GL_NVX_gpu_memory_info")) { std::printf("  not exposed\n"); return false; }
  GLint ati[4] = {}, nvx_total = 0, nvx_avail = 0, nvx_ded = 0;
  glGetIntegerv(0x87FC /* GL_TEXTURE_FREE_MEMORY_ATI */, ati);
  glGetIntegerv(0x9048 /* GL_GPU_MEMORY_INFO_TOTAL_AVAILABLE_MEMORY_NVX */, &nvx_total);
  glGetIntegerv(0x9049 /* GL_GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX */, &nvx_avail);
  glGetIntegerv(0x9047 /* GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX */, &nvx_ded);
  std::printf("  ATI texture free %d KiB (largest %d, aux %d %d); NVX total %d KiB, avail %d, dedicated %d\n",
              ati[0], ati[1], ati[2], ati[3], nvx_total, nvx_avail, nvx_ded);
  return nvx_total >= 256 * 1024 && ati[2] > 0;
}

// ---- EXT_texture_sRGB_RG8: decode before filtering, readback round trip -------------------------
static bool t_srgb_rg8() {
  if (!ext("GL_EXT_texture_sRGB_RG8")) { std::printf("  not exposed\n"); return false; }
  const char *cs =
      "#version 460\nlayout(local_size_x=1) in;\n"
      "layout(std430, binding=0) buffer B { vec4 o[3]; };\n"
      "uniform sampler2D t;\n"
      "void main(){ o[0] = texelFetch(t, ivec2(0,0), 0); o[1] = texelFetch(t, ivec2(1,0), 0);\n"
      "  o[2] = textureLod(t, vec2(0.5, 0.5), 0.0); }";  // midpoint of the two texels
  GLuint p = program({{GL_COMPUTE_SHADER, cs}}); if (!p) return false;
  GLuint t; glCreateTextures(GL_TEXTURE_2D, 1, &t); glTextureStorage2D(t, 1, GL_SRG8_EXT, 2, 1);
  uint8_t px[4] = {0, 188, 255, 188};  // R: 0 and 255, G: 188 in both
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTextureSubImage2D(t, 0, 0, 0, 2, 1, GL_RG, GL_UNSIGNED_BYTE, px);
  glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glBindTextureUnit(0, t);
  float z[12] = {}; GLuint b = ssbo(sizeof z, z, 0);
  glUseProgram(p); glDispatchCompute(1, 1, 1);
  auto r = read<float>(b, 12);
  uint8_t back[4] = {}; glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glGetTextureImage(t, 0, GL_RG, GL_UNSIGNED_BYTE, sizeof back, back);
  auto dec = [](float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
  float g = dec(188 / 255.f);  // ~0.5
  std::printf("  texel0 %.4f %.4f %.4f %.4f texel1 %.4f %.4f; mid R %.4f (decode-then-filter 0.5000, "
              "filter-then-decode %.4f); readback %u %u %u %u\n", r[0], r[1], r[2], r[3], r[4], r[5],
              r[8], dec(0.5f), back[0], back[1], back[2], back[3]);
  bool ok = std::fabs(r[0]) < 1e-4f && std::fabs(r[1] - g) < 2e-3f && r[2] == 0.f && r[3] == 1.f &&
            std::fabs(r[4] - 1.f) < 1e-4f && std::fabs(r[8] - 0.5f) < 4e-3f &&
            std::memcmp(back, px, 4) == 0;
  return ok;
}

// 64 samplers in one fragment shader (the shared samplers-64 patches): each unit has its own
// 2x1 R32UI texture (a, b) and its own wrap mode, so a wrong SAMPLER_STATE index shows up:
// texture() at u = 1.25 gives a with REPEAT (even units) and b with CLAMP_TO_EDGE (odd units);
// texelFetch(0,0) checks the surface index on its own.  Skips if fewer than 64 units.
static bool t_samplers64() {
  GLint units = 0, combined = 0;
  glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &units);
  glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &combined);
  std::printf("  MAX_TEXTURE_IMAGE_UNITS %d, MAX_COMBINED_TEXTURE_IMAGE_UNITS %d\n", units, combined);
  if (units < 64) { std::printf("  SKIP: fewer than 64 fragment texture units\n"); return true; }
  const int N = 64;
  GLuint t[N]; glCreateTextures(GL_TEXTURE_2D, N, t);
  for (int i = 0; i < N; i++) {
    uint32_t v[2] = {1000u + 7u * i, 5000u + 11u * i};
    glTextureStorage2D(t[i], 1, GL_R32UI, 2, 1);
    glTextureSubImage2D(t[i], 0, 0, 0, 2, 1, GL_RED_INTEGER, GL_UNSIGNED_INT, v);
    glTextureParameteri(t[i], GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTextureParameteri(t[i], GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTextureParameteri(t[i], GL_TEXTURE_WRAP_S, (i & 1) ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    glTextureParameteri(t[i], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTextureUnit(i, t[i]);
  }
  std::string fs = "#version 460\nlayout(std430, binding=0) writeonly buffer R { uint r[]; };\nout vec4 o;\n";
  for (int i = 0; i < N; i++) fs += "layout(binding=" + std::to_string(i) + ") uniform usampler2D s" + std::to_string(i) + ";\n";
  fs += "void main() {\n  vec2 uv = vec2(1.25, 0.5);\n";
  for (int i = 0; i < N; i++) {
    std::string n = std::to_string(i);
    fs += "  r[" + n + "] = texture(s" + n + ", uv).x; r[" + std::to_string(N + i) + "] = texelFetch(s" + n + ", ivec2(0), 0).x;\n";
  }
  fs += "  o = vec4(1); }\n";
  const char *vs = "#version 460\nvoid main(){ vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));"
                   " gl_Position = vec4(p[gl_VertexID % 3], 0, 1); }";
  GLuint p = program({{GL_VERTEX_SHADER, vs}, {GL_FRAGMENT_SHADER, fs.c_str()}});
  if (!p) { glDeleteTextures(N, t); return false; }
  GLuint R = ssbo(2 * N * 4, nullptr, 0);
  GLuint vao; glCreateVertexArrays(1, &vao); glBindVertexArray(vao); glUseProgram(p);
  glViewport(0, 0, 1, 1); glDrawArrays(GL_TRIANGLES, 0, 3);
  glMemoryBarrier(GL_ALL_BARRIER_BITS);
  auto r = read<uint32_t>(R, 2 * N);
  int bad_tex = 0, bad_fetch = 0, bad_hi = 0;
  for (int i = 0; i < N; i++) {
    uint32_t a = 1000u + 7u * i, b = 5000u + 11u * i, want = (i & 1) ? b : a;
    if (r[i] != want) { if (bad_tex + bad_fetch < 8) std::printf("  unit %d texture() got %u want %u\n", i, r[i], want); bad_tex++; if (i >= 32) bad_hi++; }
    if (r[N + i] != a) { if (bad_tex + bad_fetch < 8) std::printf("  unit %d texelFetch got %u want %u\n", i, r[N + i], a); bad_fetch++; if (i >= 32) bad_hi++; }
  }
  std::printf("  wrong: texture() %d, texelFetch %d (units 32-63: %d)\n", bad_tex, bad_fetch, bad_hi);
  for (int i = 0; i < N; i++) glBindTextureUnit(i, 0);
  glDeleteProgram(p); glDeleteVertexArrays(1, &vao); glDeleteTextures(N, t); glDeleteBuffers(1, &R);
  return bad_tex == 0 && bad_fetch == 0;
}

/* Gfx7 far loops (shared elk-gfx7-far-loop-pads): a loop whose body is ~20K instructions, past the
 * 16-bit WHILE jump range, with a divergent trip count (BREAK) and a divergent CONTINUE in the middle.
 * Each body line is v = (v << 1) ^ (v >> 3) ^ u[j]: exact integer work the compiler can't fold. */
static bool farloop_run(bool vertex) {
  const int L = 5200;  // body lines, about 4 instructions each (scalar and vec4)
  std::string body_a, body_b;
  for (int j = 0; j < L; j++) {
    std::string line = "  v = (v << 1u) ^ (v >> 3u) ^ u[" + std::to_string(j % 8) + "];\n";
    (j < L / 2 ? body_a : body_b) += line;
  }
  std::string head = "#version 460\nuniform uint u[8];\nlayout(std430, binding=0) buffer O { uint o[]; };\n";
  /* Bottom-exit loop: its only exit (a divergent BREAK) sits next to the WHILE, so only the back-jump is far.
   * A far forward BREAK/CONTINUE (e.g. a for-loop's top test) still needs NIR restructuring. */
  std::string loop = " uint v = i * 2654435761u; uint k = 0u;\n do {\n" + body_a + body_b +
                     "  k++;\n } while (k < 2u + (i & 1u));\n o[i] = v;\n";
  GLuint p;
  if (vertex) {  // HSW vertex shaders go through the vec4 generator
    std::string vs = head + "void main() { uint i = uint(gl_VertexID);\n" + loop + " gl_Position = vec4(0); gl_PointSize = 1.0; }\n";
    p = program({{GL_VERTEX_SHADER, vs.c_str()}});
  } else {
    std::string cs = head + "layout(local_size_x=64) in;\nvoid main() { uint i = gl_GlobalInvocationID.x;\n" + loop + "}\n";
    p = program({{GL_COMPUTE_SHADER, cs.c_str()}});
  }
  if (!p) return false;
  if (std::getenv("GLPROBE_COMPILE_ONLY")) { std::printf("  compiled only\n"); glDeleteProgram(p); return true; }
  glUseProgram(p);
  GLuint u[8];
  for (int k = 0; k < 8; k++) u[k] = (0x9e3779b9u * (k + 1)) ^ 0x7f4a7c15u;
  glUniform1uiv(glGetUniformLocation(p, "u"), 8, u);
  const int N = 256;
  std::vector<GLuint> init(N, 0xdeadbeefu);
  GLuint O = ssbo(init.size() * 4, init.data(), 0);
  if (vertex) {
    GLuint vao; glCreateVertexArrays(1, &vao); glBindVertexArray(vao);
    glEnable(GL_RASTERIZER_DISCARD); glDrawArrays(GL_POINTS, 0, N); glDisable(GL_RASTERIZER_DISCARD);
  } else {
    glDispatchCompute(N / 64, 1, 1);
  }
  auto o = read<GLuint>(O, init.size());
  int bad = 0;
  for (int i = 0; i < N; i++) {
    uint32_t v = (uint32_t)i * 2654435761u;
    for (uint32_t k = 0; k < 2u + (i & 1u); k++)
      for (int j = 0; j < L; j++) v = (v << 1) ^ (v >> 3) ^ u[j % 8];
    if (o[i] != v) { if (bad < 4) std::printf("  [%d] got 0x%08x want 0x%08x\n", i, o[i], v); bad++; }
  }
  std::printf("  %d wrong of %d\n", bad, N);
  glDeleteProgram(p); glDeleteBuffers(1, &O);
  return bad == 0;
}
static bool t_farloop() { return farloop_run(false); }
static bool t_farloop_vs() { return farloop_run(true); }

// ---- EXT_texture_compression_latc (compat only): LATC1/LATC2 4x4 blocks sampled with texelFetch,
// against a CPU BC4 decode.  Block A uses the 8-value mode (r0 > r1), block B the 6-value mode
// with the 0 and 255 codes.  LATC1 must read (L, L, L, 1), LATC2 (L, L, L, A).
static void bc4_decode(const uint8_t *b, float out[16]) {
  float v[8]; v[0] = b[0]; v[1] = b[1];
  if (b[0] > b[1]) for (int i = 1; i < 7; i++) v[i + 1] = ((7 - i) * b[0] + i * b[1]) / 7.f;
  else { for (int i = 1; i < 5; i++) v[i + 1] = ((5 - i) * b[0] + i * b[1]) / 5.f; v[6] = 0; v[7] = 255; }
  uint64_t bits = 0; for (int i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << (8 * i);
  for (int t = 0; t < 16; t++) out[t] = v[(bits >> (3 * t)) & 7] / 255.f;
}
static bool t_latc() {
  if (!g_use_compat || !g_use_compat()) { std::printf("  no compatibility context\n"); return false; }
  bool ok = true;
  if (!ext("GL_EXT_texture_compression_latc")) { std::printf("  not exposed\n"); ok = false; }
  const uint8_t A[8] = {220, 30, 0x88, 0xc6, 0xfa, 0x05, 0x39, 0x77};   // r0 > r1: 8-value mode
  const uint8_t B[8] = {40, 200, 0x3f, 0xb1, 0x6d, 0xc8, 0x0e, 0x92};   // r0 <= r1: 6 values + 0, 255
  const char *cs =
      "#version 460 compatibility\nlayout(local_size_x=16) in;\n"
      "layout(std430, binding=0) buffer O { vec4 o[]; };\n"
      "uniform sampler2D t;\n"
      "void main(){ uint i = gl_LocalInvocationID.x; o[i] = texelFetch(t, ivec2(i & 3u, i >> 2), 0); }";
  GLuint p = ok ? program({{GL_COMPUTE_SHADER, cs}}) : 0;
  if (!p) { g_use_core(); return false; }
  float la[16], lb[16]; bc4_decode(A, la); bc4_decode(B, lb);
  for (int pass = 0; pass < 2; pass++) {  // 0: LATC1 (block A), 1: LATC2 (L = block A, A = block B)
    GLenum fmt = pass ? 0x8C72 /* COMPRESSED_LUMINANCE_ALPHA_LATC2 */ : 0x8C70 /* COMPRESSED_LUMINANCE_LATC1 */;
    uint8_t data[16]; std::memcpy(data, A, 8); std::memcpy(data + 8, B, 8);
    GLuint t; glCreateTextures(GL_TEXTURE_2D, 1, &t); glTextureStorage2D(t, 1, fmt, 4, 4);
    glCompressedTextureSubImage2D(t, 0, 0, 0, 4, 4, fmt, pass ? 16 : 8, data);
    glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTextureUnit(0, t);
    std::vector<float> z(64, -1.f); GLuint b = ssbo(z.size() * 4, z.data(), 0);
    glUseProgram(p); glDispatchCompute(1, 1, 1);
    auto r = read<float>(b, 64); int bad = 0;
    for (int i = 0; i < 16; i++) {
      float want[4] = {la[i], la[i], la[i], pass ? lb[i] : 1.f};
      for (int c = 0; c < 4; c++)
        if (std::fabs(r[4 * i + c] - want[c]) > 0.006f) {
          if (bad < 4) std::printf("  %s texel %d.%d got %.4f want %.4f\n", pass ? "LATC2" : "LATC1", i, c, r[4 * i + c], want[c]);
          bad++;
        }
    }
    std::printf("  %s: %d wrong of 64\n", pass ? "LATC2" : "LATC1", bad);
    ok &= bad == 0;
    glDeleteTextures(1, &t); glDeleteBuffers(1, &b);
  }
  glDeleteProgram(p); g_use_core();
  return ok;
}

// ---- INTEL_shader_integer_functions2 in a compute (scalar) and a vertex (vec4) shader ------------
static const char *kIntFn2Body =
    "  uint x = a[i], y = b[i]; int sx = int(x), sy = int(y);\n"
    "  r[12*i] = countLeadingZeros(x); r[12*i+1] = uint(countTrailingZeros(sy));\n"
    "  r[12*i+2] = absoluteDifference(x, y); r[12*i+3] = absoluteDifference(sx, sy);\n"
    "  r[12*i+4] = addSaturate(x, y); r[12*i+5] = uint(addSaturate(sx, sy));\n"
    "  r[12*i+6] = subtractSaturate(x, y); r[12*i+7] = uint(subtractSaturate(sx, sy));\n"
    "  r[12*i+8] = average(x, y); r[12*i+9] = uint(averageRounded(sx, sy));\n"
    "  r[12*i+10] = multiply32x16(x, y); r[12*i+11] = uint(multiply32x16(sx, sy));\n";
static std::vector<uint32_t> intfn2_ref(const std::vector<uint32_t> &a, const std::vector<uint32_t> &b) {
  std::vector<uint32_t> r(a.size() * 12);
  for (size_t i = 0; i < a.size(); i++) {
    uint32_t x = a[i], y = b[i]; int32_t sx = (int32_t)x, sy = (int32_t)y; uint32_t *o = &r[12 * i];
    o[0] = x ? __builtin_clz(x) : 32; o[1] = sy ? __builtin_ctz((uint32_t)sy) : 32;
    o[2] = x > y ? x - y : y - x; o[3] = (uint32_t)(sx > sy ? (int64_t)sx - sy : (int64_t)sy - sx);
    o[4] = (uint64_t)x + y > 0xffffffffu ? 0xffffffffu : x + y;
    int64_t s = (int64_t)sx + sy; o[5] = (uint32_t)(int32_t)std::min<int64_t>(INT32_MAX, std::max<int64_t>(INT32_MIN, s));
    o[6] = x > y ? x - y : 0;
    int64_t d = (int64_t)sx - sy; o[7] = (uint32_t)(int32_t)std::min<int64_t>(INT32_MAX, std::max<int64_t>(INT32_MIN, d));
    o[8] = (uint32_t)(((uint64_t)x + y) >> 1);
    o[9] = (uint32_t)(int32_t)(((int64_t)sx + sy + 1) >> 1);
    o[10] = x * (y & 0xffffu);
    o[11] = (uint32_t)(sx * (int32_t)(int16_t)(sy & 0xffff));
  }
  return r;
}
static bool intfn2_run(bool vertex) {
  if (!ext("GL_INTEL_shader_integer_functions2")) { std::printf("  (no GL_INTEL_shader_integer_functions2)\n"); return false; }
  const int N = 1024;
  std::vector<uint32_t> a(N), b(N); uint32_t s = 0x9e3779b9u;
  auto nx = [&] { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; };
  for (int i = 0; i < N; i++) {
    a[i] = nx(); b[i] = nx();
    switch (i & 7) {  // edge cases: zeros, saturation, sign extremes
      case 1: a[i] = 0; break; case 2: b[i] = 0; break; case 3: a[i] = 0xffffffffu; break;
      case 4: a[i] = 0x7fffffffu; b[i] = 1; break; case 5: a[i] = 0x80000000u; b[i] = 0xffffffffu; break;
      default: break;
    }
  }
  std::string head = "#version 460\n#extension GL_INTEL_shader_integer_functions2 : require\n"
                     "layout(std430, binding=0) readonly buffer A { uint a[]; };\n"
                     "layout(std430, binding=1) readonly buffer B { uint b[]; };\n"
                     "layout(std430, binding=2) writeonly buffer R { uint r[]; };\n";
  GLuint p;
  if (vertex) {
    std::string vs = head + "void main() { uint i = uint(gl_VertexID);\n" + kIntFn2Body + "  gl_Position = vec4(0); gl_PointSize = 1.0; }\n";
    p = program({{GL_VERTEX_SHADER, vs.c_str()}});
  } else {
    std::string cs = head + "layout(local_size_x=64) in;\nvoid main() { uint i = gl_GlobalInvocationID.x;\n" + kIntFn2Body + "}\n";
    p = program({{GL_COMPUTE_SHADER, cs.c_str()}});
  }
  if (!p) return false;
  if (std::getenv("GLPROBE_COMPILE_ONLY")) { std::printf("  compiled only\n"); glDeleteProgram(p); return true; }
  GLuint A = ssbo(N * 4, a.data(), 0), B = ssbo(N * 4, b.data(), 1), R = ssbo(N * 48, nullptr, 2);
  glUseProgram(p);
  if (vertex) {
    GLuint vao; glCreateVertexArrays(1, &vao); glBindVertexArray(vao);
    glEnable(GL_RASTERIZER_DISCARD); glDrawArrays(GL_POINTS, 0, N); glDisable(GL_RASTERIZER_DISCARD);
  } else {
    glDispatchCompute(N / 64, 1, 1);
  }
  auto r = read<uint32_t>(R, N * 12), ref = intfn2_ref(a, b);
  static const char *fn[12] = {"clz", "ctz", "absdiff_u", "absdiff_i", "addsat_u", "addsat_i",
                               "subsat_u", "subsat_i", "avg_u", "avground_i", "mul32x16_u", "mul32x16_i"};
  int bad = 0, badfn[12] = {};
  for (size_t i = 0; i < r.size(); i++) if (r[i] != ref[i]) {
    if (bad < 4) std::printf("  [%zu] %s(0x%08x, 0x%08x) got 0x%08x want 0x%08x\n", i / 12, fn[i % 12], a[i / 12], b[i / 12], r[i], ref[i]);
    bad++; badfn[i % 12]++;
  }
  if (bad) { std::printf("  wrong per function:"); for (int f = 0; f < 12; f++) if (badfn[f]) std::printf(" %s=%d", fn[f], badfn[f]); std::printf("\n"); }
  glDeleteProgram(p); GLuint bs[3] = {A, B, R}; glDeleteBuffers(3, bs);
  return bad == 0;
}
static bool t_intfn2_cs() { return intfn2_run(false); }
static bool t_intfn2_vs() { return intfn2_run(true); }

static bool t_limits() {  // capability dump for caps-<kit>.json: LIMIT name value...
  struct L { const char *n; GLenum e; } li[] = {
      {"MAX_TEXTURE_SIZE", GL_MAX_TEXTURE_SIZE},
      {"MAX_3D_TEXTURE_SIZE", GL_MAX_3D_TEXTURE_SIZE},
      {"MAX_CUBE_MAP_TEXTURE_SIZE", GL_MAX_CUBE_MAP_TEXTURE_SIZE},
      {"MAX_ARRAY_TEXTURE_LAYERS", GL_MAX_ARRAY_TEXTURE_LAYERS},
      {"MAX_RENDERBUFFER_SIZE", GL_MAX_RENDERBUFFER_SIZE},
      {"MAX_SAMPLES", GL_MAX_SAMPLES},
      {"MAX_COLOR_TEXTURE_SAMPLES", GL_MAX_COLOR_TEXTURE_SAMPLES},
      {"MAX_DEPTH_TEXTURE_SAMPLES", GL_MAX_DEPTH_TEXTURE_SAMPLES},
      {"MAX_INTEGER_SAMPLES", GL_MAX_INTEGER_SAMPLES},
      {"MAX_FRAMEBUFFER_SAMPLES", GL_MAX_FRAMEBUFFER_SAMPLES},
      {"MAX_COLOR_ATTACHMENTS", GL_MAX_COLOR_ATTACHMENTS},
      {"MAX_DRAW_BUFFERS", GL_MAX_DRAW_BUFFERS},
      {"MAX_DUAL_SOURCE_DRAW_BUFFERS", GL_MAX_DUAL_SOURCE_DRAW_BUFFERS},
      {"MAX_VIEWPORTS", GL_MAX_VIEWPORTS},
      {"MAX_FRAMEBUFFER_WIDTH", GL_MAX_FRAMEBUFFER_WIDTH},
      {"MAX_FRAMEBUFFER_HEIGHT", GL_MAX_FRAMEBUFFER_HEIGHT},
      {"MAX_FRAMEBUFFER_LAYERS", GL_MAX_FRAMEBUFFER_LAYERS},
      {"MAX_VERTEX_ATTRIBS", GL_MAX_VERTEX_ATTRIBS},
      {"MAX_VERTEX_UNIFORM_COMPONENTS", GL_MAX_VERTEX_UNIFORM_COMPONENTS},
      {"MAX_FRAGMENT_UNIFORM_COMPONENTS", GL_MAX_FRAGMENT_UNIFORM_COMPONENTS},
      {"MAX_UNIFORM_BLOCK_SIZE", GL_MAX_UNIFORM_BLOCK_SIZE},
      {"MAX_UNIFORM_BUFFER_BINDINGS", GL_MAX_UNIFORM_BUFFER_BINDINGS},
      {"MAX_COMBINED_UNIFORM_BLOCKS", GL_MAX_COMBINED_UNIFORM_BLOCKS},
      {"MAX_TEXTURE_IMAGE_UNITS", GL_MAX_TEXTURE_IMAGE_UNITS},
      {"MAX_COMBINED_TEXTURE_IMAGE_UNITS", GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS},
      {"MAX_VERTEX_TEXTURE_IMAGE_UNITS", GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS},
      {"MAX_IMAGE_UNITS", GL_MAX_IMAGE_UNITS},
      {"MAX_COMBINED_IMAGE_UNIFORMS", GL_MAX_COMBINED_IMAGE_UNIFORMS},
      {"MAX_FRAGMENT_IMAGE_UNIFORMS", GL_MAX_FRAGMENT_IMAGE_UNIFORMS},
      {"MAX_COMPUTE_IMAGE_UNIFORMS", GL_MAX_COMPUTE_IMAGE_UNIFORMS},
      {"MAX_SHADER_STORAGE_BUFFER_BINDINGS", GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS},
      {"MAX_COMBINED_SHADER_STORAGE_BLOCKS", GL_MAX_COMBINED_SHADER_STORAGE_BLOCKS},
      {"MAX_FRAGMENT_SHADER_STORAGE_BLOCKS", GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS},
      {"MAX_COMPUTE_SHADER_STORAGE_BLOCKS", GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS},
      {"MAX_ATOMIC_COUNTER_BUFFER_BINDINGS", GL_MAX_ATOMIC_COUNTER_BUFFER_BINDINGS},
      {"MAX_COMBINED_ATOMIC_COUNTERS", GL_MAX_COMBINED_ATOMIC_COUNTERS},
      {"MAX_TESS_GEN_LEVEL", GL_MAX_TESS_GEN_LEVEL},
      {"MAX_PATCH_VERTICES", GL_MAX_PATCH_VERTICES},
      {"MAX_GEOMETRY_OUTPUT_VERTICES", GL_MAX_GEOMETRY_OUTPUT_VERTICES},
      {"MAX_GEOMETRY_SHADER_INVOCATIONS", GL_MAX_GEOMETRY_SHADER_INVOCATIONS},
      {"MAX_VERTEX_STREAMS", GL_MAX_VERTEX_STREAMS},
      {"MAX_TRANSFORM_FEEDBACK_BUFFERS", GL_MAX_TRANSFORM_FEEDBACK_BUFFERS},
      {"MAX_TRANSFORM_FEEDBACK_INTERLEAVED_COMPONENTS", GL_MAX_TRANSFORM_FEEDBACK_INTERLEAVED_COMPONENTS},
      {"MAX_COMPUTE_SHARED_MEMORY_SIZE", GL_MAX_COMPUTE_SHARED_MEMORY_SIZE},
      {"MAX_COMPUTE_WORK_GROUP_INVOCATIONS", GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS},
      {"MAX_COMPUTE_UNIFORM_COMPONENTS", GL_MAX_COMPUTE_UNIFORM_COMPONENTS},
      {"MAX_TEXTURE_BUFFER_SIZE", GL_MAX_TEXTURE_BUFFER_SIZE},
      {"MAX_ELEMENTS_VERTICES", GL_MAX_ELEMENTS_VERTICES},
      {"MAX_ELEMENTS_INDICES", GL_MAX_ELEMENTS_INDICES},
      {"MAX_CLIP_DISTANCES", GL_MAX_CLIP_DISTANCES},
      {"MAX_CULL_DISTANCES", GL_MAX_CULL_DISTANCES},
      {"MAX_COMBINED_CLIP_AND_CULL_DISTANCES", GL_MAX_COMBINED_CLIP_AND_CULL_DISTANCES},
      {"MAX_SAMPLE_MASK_WORDS", GL_MAX_SAMPLE_MASK_WORDS},
      {"MIN_PROGRAM_TEXEL_OFFSET", GL_MIN_PROGRAM_TEXEL_OFFSET},
      {"MAX_PROGRAM_TEXEL_OFFSET", GL_MAX_PROGRAM_TEXEL_OFFSET},
      {"MIN_PROGRAM_TEXTURE_GATHER_OFFSET", GL_MIN_PROGRAM_TEXTURE_GATHER_OFFSET},
      {"MAX_PROGRAM_TEXTURE_GATHER_OFFSET", GL_MAX_PROGRAM_TEXTURE_GATHER_OFFSET},
      {"MAX_SUBROUTINES", GL_MAX_SUBROUTINES},
      {"MAX_VARYING_COMPONENTS", GL_MAX_VARYING_COMPONENTS},
      {"UNIFORM_BUFFER_OFFSET_ALIGNMENT", GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT},
      {"SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT", GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT},
      {"TEXTURE_BUFFER_OFFSET_ALIGNMENT", GL_TEXTURE_BUFFER_OFFSET_ALIGNMENT},
      {"MAX_SERVER_WAIT_TIMEOUT", GL_MAX_SERVER_WAIT_TIMEOUT},
      {"NUM_EXTENSIONS", GL_NUM_EXTENSIONS},
      {"NUM_SHADER_BINARY_FORMATS", GL_NUM_SHADER_BINARY_FORMATS},
      {"NUM_PROGRAM_BINARY_FORMATS", GL_NUM_PROGRAM_BINARY_FORMATS},
      {"NUM_SPIR_V_EXTENSIONS", GL_NUM_SPIR_V_EXTENSIONS}};
  for (auto &l : li) { GLint64 v[2] = {0, 0}; glGetInteger64v(l.e, v); std::printf("LIMIT %s %" PRId64 "\n", l.n, v[0]); }
  for (int i = 0; i < 3; i++) { GLint v = 0; glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, i, &v); std::printf("LIMIT MAX_COMPUTE_WORK_GROUP_COUNT_%d %d\n", i, v); }
  for (int i = 0; i < 3; i++) { GLint v = 0; glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, i, &v); std::printf("LIMIT MAX_COMPUTE_WORK_GROUP_SIZE_%d %d\n", i, v); }
  struct F { const char *n; GLenum e; } lf[] = {{"MAX_TEXTURE_LOD_BIAS", GL_MAX_TEXTURE_LOD_BIAS}, {"MAX_TEXTURE_MAX_ANISOTROPY", GL_MAX_TEXTURE_MAX_ANISOTROPY}, {"POINT_SIZE_RANGE", GL_POINT_SIZE_RANGE}, {"ALIASED_LINE_WIDTH_RANGE", GL_ALIASED_LINE_WIDTH_RANGE}, {"MIN_SAMPLE_SHADING_VALUE", GL_MIN_SAMPLE_SHADING_VALUE}};
  for (auto &l : lf) { GLfloat v[2] = {0, 0}; glGetFloatv(l.e, v); std::printf("LIMITF %s %g %g\n", l.n, v[0], v[1]); }
  while (glGetError() != GL_NO_ERROR) {}  // an unknown enum is reported as 0, not a failure
  GLint n = 0; glGetIntegerv(GL_NUM_EXTENSIONS, &n);
  for (int i = 0; i < n; i++) std::printf("EXT %s\n", (const char *)glGetStringi(GL_EXTENSIONS, i));
  return true;
}

int main(int argc, char **argv) {
  void *egl = dlopen("libEGL.so.1", RTLD_NOW);
  if (!egl) { std::printf("RESULT no libEGL\n"); return 2; }
  auto gpa = (PFNEGLGETPROCADDRESSPROC)dlsym(egl, "eglGetProcAddress");
  auto getPlatformDisplay = (PFNEGLGETPLATFORMDISPLAYEXTPROC)gpa("eglGetPlatformDisplayEXT");
  auto eglInit = (PFNEGLINITIALIZEPROC)gpa("eglInitialize");
  auto eglBind = (PFNEGLBINDAPIPROC)gpa("eglBindAPI");
  auto eglCtx = (PFNEGLCREATECONTEXTPROC)gpa("eglCreateContext");
  auto eglCur = (PFNEGLMAKECURRENTPROC)gpa("eglMakeCurrent");
  auto eglChoose = (PFNEGLCHOOSECONFIGPROC)gpa("eglChooseConfig");
  EGLDisplay d = getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  EGLint maj, min;
  if (!d || !eglInit(d, &maj, &min)) { std::printf("RESULT no EGL display\n"); return 2; }
  eglBind(EGL_OPENGL_API);
  EGLint ca[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE}; EGLConfig cfg; EGLint nc = 0;
  eglChoose(d, ca, &cfg, 1, &nc);
  EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6,
                   EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
  EGLContext c = eglCtx(d, nc ? cfg : nullptr, EGL_NO_CONTEXT, attr);
  if (!c || !eglCur(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { std::printf("RESULT no GL 4.6 context\n"); return 2; }
  {  // compatibility-profile context sharing nothing, for compat-only tests (t_latc)
    EGLint cattr[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6,
                      EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT, EGL_NONE};
    EGLContext cc = eglCtx(d, nc ? cfg : nullptr, EGL_NO_CONTEXT, cattr);
    g_use_compat = [=] {
      if (!cc || !eglCur(d, EGL_NO_SURFACE, EGL_NO_SURFACE, cc)) return false;
      GLuint f, r; glCreateFramebuffers(1, &f); glCreateRenderbuffers(1, &r);
      glNamedRenderbufferStorage(r, GL_RGBA8, 1, 1); glNamedFramebufferRenderbuffer(f, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, r);
      glBindFramebuffer(GL_FRAMEBUFFER, f); glViewport(0, 0, 1, 1); return true;
    };
    g_use_core = [=] { return (bool)eglCur(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c); };
  }
#define LOAD(T, n) n = (T)gpa(#n);
  GLF(LOAD)
  std::printf("GL %s | %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
  struct T { const char *n; std::function<bool()> f; } ts[] = {
      {"int64_cs", t_int64_cs}, {"int64_vs", t_int64_vs}, {"subgroup_cs", t_subgroup_cs},
      {"image1darray_vs", t_image1darray_vs}, {"image1darray_cs", t_image1darray_cs},
      {"sample_locations", t_sample_locations}, {"interlock", t_interlock},
      {"float_atomics", t_float_atomics}, {"meminfo", t_meminfo}, {"srgb_rg8", t_srgb_rg8}, {"tess", t_tess}, {"tex3d_offset", t_tex3d_offset}, {"fp64_indirect", t_fp64_indirect},
      {"texoffset_vs", t_texoffset_vs}, {"texoffset_cs", t_texoffset_cs}, {"samplers64", t_samplers64}, {"farloop", t_farloop}, {"farloop_vs", t_farloop_vs},
      {"latc", t_latc}, {"intfn2_cs", t_intfn2_cs}, {"intfn2_vs", t_intfn2_vs}, {"limits", t_limits}};
  // surfaceless context has no default framebuffer: bind a 1x1 FBO so draws are valid
  GLuint fb, rb; glCreateFramebuffers(1, &fb); glCreateRenderbuffers(1, &rb);
  glNamedRenderbufferStorage(rb, GL_RGBA8, 1, 1); glNamedFramebufferRenderbuffer(fb, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
  glBindFramebuffer(GL_FRAMEBUFFER, fb); glViewport(0, 0, 1, 1);
  int run = 0;
  for (auto &t : ts) {
    bool want = argc < 2;
    for (int i = 1; i < argc; i++) want |= !std::strcmp(argv[i], t.n);
    if (!want) continue;
    run++; std::fflush(stdout);
    while (glGetError() != GL_NO_ERROR) {}
    bool ok = t.f();
    for (GLenum e; (e = glGetError()) != GL_NO_ERROR;) { std::printf("  GL error 0x%x\n", e); ok = false; }
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", t.n); std::fflush(stdout);
    if (!ok) failures++;
  }
  std::printf("RESULT %d/%d passed\n", run - failures, run);
  return failures ? 1 : 0;
}

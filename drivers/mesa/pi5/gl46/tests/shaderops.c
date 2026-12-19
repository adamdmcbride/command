// shaderops: runs GLSL built-ins from shader-op extensions (in a compute shader, on edge-case
// inputs) and checks each result against a C reference or known pixels. One case per extension:
//   intfn2   GL_INTEL_shader_integer_functions2 (countLeadingZeros, countTrailingZeros,
//            absoluteDifference, addSaturate, subtractSaturate, average, averageRounded,
//            multiply32x16, signed and unsigned)
//   fatomic  GL_NV_shader_atomic_float and GL_INTEL_shader_atomic_float_minmax: 64 invocations
//            add, min, max, exchange and compare-exchange floats in an SSBO, in shared memory
//            and (add, exchange) in an r32f image; the sums are exact in binary.
//   mview    GL_OVR_multiview2: one draw into a 4-layer texture array (layers 1-3 as 3 views,
//            plus a depth array); the VS moves the triangle and the FS colours it by
//            gl_ViewID_OVR, and each layer is read back. glClear must clear every view.
//   ballot   ARB_shader_ballot in each stage (vs, tcs, tes, gs, fs, cs), with the
//            snippets of KHR-GL46.shader_ballot_tests (masks, ballotARB, readInvocationARB):
//            every pixel (or compute invocation) must report 1. Names the stage that fails.
//   septf    transform feedback from a separable program pipeline whose vertex program also
//            names TF varyings (KHR-GL46.separable_programs_tf): with a geometry or a
//            tessellation evaluation program bound, only that stage's varyings are captured.
//            Prints the captured words and the primitives-written count.
//   tfgap    transform feedback layouts that skip components, from a geometry shader: two
//            vertex streams whose buffers are the same memory, stream 0 writing words 0-3 and
//            stream 1 words 4-7 of each 8-word record (KHR-GL46.transform_feedback3
//            .multiple_streams), and one stream with leading, middle and trailing skips over
//            a sentinel-filled buffer. Skipped words must keep their old contents.
//   fbogodot framebuffer completeness of every attachment set Godot's GL Compatibility renderer
//            makes in a desktop core context (2D render target, 3D internal, back and glow
//            buffers, MSAA): RGBA8 / RGB10_A2 / RGBA16F / R11F_G11F_B10F colour textures with
//            and without a DEPTH24_STENCIL8 texture on GL_DEPTH_STENCIL_ATTACHMENT, plus
//            renderbuffer and multisample variants. Every set must be complete (36054 =
//            GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT was Godot's failure on desktop GL 4.0).
//   samp32   32 samplers in one fragment shader (V3D has no sampler slot table; the driver
//            reports 32 per stage): GL_MAX_TEXTURE_IMAGE_UNITS and the vertex/geometry/compute
//            counts must be 32, and an FS summing one texel from each of 32 1x1 R32UI
//            textures holding 1<<i must write 0xffffffff (every unit reached, none aliased).
//   vpswz    NV_viewport_swizzle: a strip over x in [-1, -0.5] drawn with x negated must
//            cover x in [0.5, 1]; with x and y exchanged it must cover the bottom quarter
//            instead; a third draw through viewport 1 (gl_ViewportIndex from a GS) gets
//            viewport 1's swizzle and viewport 0's must not apply.
//   teslayer ARB_shader_viewport_layer_array from a TES (emulated tessellation): a quad
//            patch covering the screen, gl_Layer = 2 and gl_ViewportIndex = 1 (the right
//            half), into a 4-layer array. Only layer 2's right half may be drawn.
//   csderiv  NV_compute_shader_derivatives: with derivative_group_quadsNV (8x8 groups) and
//            derivative_group_linearNV (64x1), dFdx/dFdy of linear functions of the local
//            ID, and texture() on a 4-level mip chain whose levels have distinct colours,
//            at a coordinate scale that selects level 2.
//   half     AMD_gpu_shader_half_float: half vertex data converted to float16_t, half arithmetic in VS
//            and FS, f16vec4 varyings (flat and smooth), a float16_t UBO member, and a
//            compute shader that writes float16_t values to an SSBO (read back as halves).
//   cfmt     3DFX_texture_compression_FXT1 (core context: a solid 8x4 image compressed by
//            Mesa, sampled back) and AMD_compressed_ATC_texture (ES 3.2 context: hand-made
//            blocks in both colour modes and with interpolated alpha, each texel checked
//            against the palette of AMD's Compressonator decoder).
//   tesssbo  storage buffers and atomic counters in the emulated tessellation stages: 2
//            patches of 3 vertices, inner/outer level 1 (one triangle per patch). The VS,
//            TCS and TES each add to their own SSBO counter and atomic counter, the TCS
//            and TES store gl_InvocationID / gl_TessCoord sums by primitive. Checked: the
//            TCS ran exactly 6 times, the VS at least 6, the TES at least 6 (3 corners per
//            patch), both counters of a stage agree, stored values are right, pixels drawn.
//   wrapemu  GL_CLAMP, GL_MIRROR_CLAMP_EXT, GL_MIRROR_CLAMP_TO_BORDER_EXT (emulated in the
//            shader) and GL_MIRROR_CLAMP_TO_EDGE (hardware), linear filtering, 4.6
//            compatibility context, a 4x4 texture with distinct columns and a red border:
//            textureLod at 14 coordinates from -1.3 to 1.5, with texel offsets 0, -1 and +1,
//            at level 0, at level 1 (mipmapped) and at LOD 0.5 (blend of the two), and an
//            implicit-LOD fragment shader across the same range; each value is checked
//            against the EXT_texture_mirror_clamp formulas (as softpipe implements them).
//   astcdm   EXT_texture_compression_astc_decode_mode (ES 3.2 context): a void-extent ASTC
//            4x4 block of unorm16 colour (0x81f0, 0, 0xffff, 0x4000) read with texelFetch in a
//            compute shader, default decoding (16-bit float: 0x81f0/65535 within half
//            precision) and GL_RGBA8 decoding (the top 8 bits: 0x81/255, 0x40/255).
//   ffilter  linear filtering of 32-bit float textures (OES_texture_float_linear; done in the
//            shader): an RGBA32F 4x4 texture with mipmaps (GL_REPEAT), read with textureLod at
//            16 points at LOD 0, 1 and 0.5 (LINEAR_MIPMAP_LINEAR), with offsets 0 and +1, an
//            R32F 1D texture (CLAMP_TO_EDGE), an R32F rectangle texture and an RGBA32F cube map, against a CPU
//            bilinear reference; and an ES 3.2 context reporting GL_OES_texture_float_linear.
//   minmax   ARB_texture_filter_minmax (done in the shader): an RGBA8 4x4 texture with
//            GL_REPEAT and linear filtering, reduction MIN and MAX, textureLod at 16 points
//            (some exactly on texel centres, where the zero-weight texels must not count),
//            against the min/max of the footprint texels with non-zero weight.
//   snormrt  EXT_render_snorm (ES 3.2 context): RGBA8_SNORM, RG8_SNORM and R8_SNORM textures
//            as colour attachments: complete, cleared to (-0.5, 0.25, -1, 1), read back as
//            BYTE; then a draw of (0.75, -0.75, 0.5, -2) with ONE/ONE additive blending, read
//            back (clamped sums -> 0.25, -0.5, -0.5, 0 with the formats' missing channels).
//   tbo      ARB_texture_buffer_object in a 4.6 compatibility context: buffer textures of
//            GL_ALPHA8, GL_LUMINANCE8, GL_LUMINANCE8_ALPHA8, GL_INTENSITY8, GL_R8, GL_RG8,
//            GL_RGBA8, GL_ALPHA16F, GL_LUMINANCE32F, GL_INTENSITY32UI-style formats read with
//            texelFetch in a compute shader; every channel checked against the GL rules.
//   msrtt    GL_EXT_multisampled_render_to_texture (ES 3.2 context): a single-sampled
//            texture attached with 4 samples. A triangle edge must come out resolved
//            (blended), and a second pass after glFinish (which loads the resolved texels
//            back into the samples) must blend its own edges against them, not against 0.
//   shaderops [case,...]     prints "CASE name pass|FAIL ...", "SKIP name (no extension)", END.
// PROBE_NOGPU=1: compile and link only (the M5 no-device shim cannot run a dispatch).
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <execinfo.h>
#include <signal.h>
#include <unistd.h>

static int cases, failed;

static int has_ext(const char *e)
{
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; i++)
        if (!strcmp((const char *)glGetStringi(GL_EXTENSIONS, i), e))
            return 1;
    return 0;
}

static GLuint compute(const char *src)
{
    GLuint s = glCreateShader(GL_COMPUTE_SHADER), p = glCreateProgram();
    char log[4096];
    GLint ok = 0;
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        printf("  compile: %s\n", log);
        return 0;
    }
    glAttachShader(p, s);
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    glDeleteShader(s);
    if (!ok) {
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        printf("  link: %s\n", log);
        return 0;
    }
    return p;
}

#define N 16
static const uint32_t A[N] = {0, 1, 2, 0x7fffffffu, 0x80000000u, 0xffffffffu, 0x12345678u, 0xfffe0001u,
                              5, 0x40000000u, 0x0000ffffu, 0x00010000u, 0xdeadbeefu, 3, 0x7ffffffeu, 0x80000001u};
static const uint32_t B[N] = {0, 0xffffffffu, 3, 1, 0xffffffffu, 0xffffffffu, 0x9abcdef0u, 0x00007fffu,
                              0xfffffffbu, 0x40000000u, 0x8001u, 0xffffu, 0x01234567u, 0x80000000u, 2, 0x80000001u};
enum { OPS = 16 };
static const char *opname[OPS] = {"clz.u", "ctz.u", "clz.i", "absdiff.u", "absdiff.i", "addsat.u", "addsat.i",
                                  "subsat.u", "subsat.i", "avg.u", "avg.i", "avgr.u", "avgr.i", "mul32x16.u",
                                  "mul32x16.i", "clz.0"};

static uint32_t ref(int op, uint32_t a, uint32_t b)
{
    int32_t ia = (int32_t)a, ib = (int32_t)b;
    int64_t s;
    switch (op) {
    case 0: return a ? (uint32_t)__builtin_clz(a) : 32;
    case 1: return a ? (uint32_t)__builtin_ctz(a) : 32;
    case 2: return a ? (uint32_t)__builtin_clz(a) : 32;   /* int countLeadingZeros(int) counts bits too */
    case 3: return a > b ? a - b : b - a;
    case 4: return (uint32_t)(ia > ib ? (int64_t)ia - ib : (int64_t)ib - ia);
    case 5: return (uint64_t)a + b > 0xffffffffu ? 0xffffffffu : a + b;
    case 6: s = (int64_t)ia + ib; return (uint32_t)(int32_t)(s > INT32_MAX ? INT32_MAX : s < INT32_MIN ? INT32_MIN : s);
    case 7: return a > b ? a - b : 0;
    case 8: s = (int64_t)ia - ib; return (uint32_t)(int32_t)(s > INT32_MAX ? INT32_MAX : s < INT32_MIN ? INT32_MIN : s);
    case 9: return (uint32_t)(((uint64_t)a + b) >> 1);
    case 10: return (uint32_t)(int32_t)(((int64_t)ia + ib) >> 1);
    case 11: return (uint32_t)(((uint64_t)a + b + 1) >> 1);
    case 12: return (uint32_t)(int32_t)(((int64_t)ia + ib + 1) >> 1);
    case 13: return a * (uint16_t)b;
    case 14: return (uint32_t)(ia * (int16_t)b);
    case 15: return 32;
    }
    return 0;
}

static void intfn2(int nogpu)
{
    static const char *src =
        "#version 460\n#extension GL_INTEL_shader_integer_functions2 : require\n"
        "layout(local_size_x = 16) in;\n"
        "layout(std430, binding = 0) readonly buffer In { uint a[16]; uint b[16]; };\n"
        "layout(std430, binding = 1) writeonly buffer Out { uint r[]; };\n"
        "void main() {\n"
        "  uint i = gl_LocalInvocationID.x, x = a[i], y = b[i]; int sx = int(x), sy = int(y);\n"
        "  uint o = i * 16u;\n"
        "  r[o + 0u] = countLeadingZeros(x);\n"
        "  r[o + 1u] = countTrailingZeros(x);\n"
        "  r[o + 2u] = uint(countLeadingZeros(sx));\n"
        "  r[o + 3u] = absoluteDifference(x, y);\n"
        "  r[o + 4u] = absoluteDifference(sx, sy);\n"
        "  r[o + 5u] = addSaturate(x, y);\n"
        "  r[o + 6u] = uint(addSaturate(sx, sy));\n"
        "  r[o + 7u] = subtractSaturate(x, y);\n"
        "  r[o + 8u] = uint(subtractSaturate(sx, sy));\n"
        "  r[o + 9u] = average(x, y);\n"
        "  r[o + 10u] = uint(average(sx, sy));\n"
        "  r[o + 11u] = averageRounded(x, y);\n"
        "  r[o + 12u] = uint(averageRounded(sx, sy));\n"
        "  r[o + 13u] = multiply32x16(x, y);\n"
        "  r[o + 14u] = uint(multiply32x16(sx, sy));\n"
        "  r[o + 15u] = countLeadingZeros(0u * x);\n"
        "}\n";
    cases++;
    if (!has_ext("GL_INTEL_shader_integer_functions2")) {
        cases--;
        printf("SKIP intfn2 (no extension)\n");
        return;
    }
    GLuint p = compute(src);
    if (!p) {
        failed++;
        printf("CASE intfn2 FAIL build\n");
        return;
    }
    if (nogpu) {
        printf("CASE intfn2 pass (built)\n");
        return;
    }
    GLuint buf[2];
    uint32_t in[2 * N], out[N * OPS];
    memcpy(in, A, sizeof A);
    memcpy(in + N, B, sizeof B);
    memset(out, 0xcd, sizeof out);
    glGenBuffers(2, buf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf[0]);
    glBufferData(GL_SHADER_STORAGE_BUFFER, sizeof in, in, GL_STATIC_DRAW);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, buf[1]);
    glBufferData(GL_SHADER_STORAGE_BUFFER, sizeof out, out, GL_STATIC_READ);
    glUseProgram(p);
    glDispatchCompute(1, 1, 1);
    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof out, out);
    int bad = 0;
    for (int i = 0; i < N; i++)
        for (int op = 0; op < OPS; op++) {
            uint32_t want = ref(op, A[i], B[i]), got = out[i * OPS + op];
            if (got != want && bad++ < 8)
                printf("  %s(0x%08x, 0x%08x) got 0x%08x want 0x%08x\n", opname[op], A[i], B[i], got, want);
        }
    if (glGetError() != GL_NO_ERROR)
        bad++;
    failed += bad != 0;
    printf("CASE intfn2 %s (%d of %d results wrong)\n", bad ? "FAIL" : "pass", bad, N * OPS);
    glDeleteBuffers(2, buf);
    glDeleteProgram(p);
}

static void fatomic(int nogpu)
{
    static const char *src =
        "#version 460\n#extension GL_NV_shader_atomic_float : require\n"
        "#extension GL_INTEL_shader_atomic_float_minmax : require\n"
        "layout(local_size_x = 64) in;\n"
        "layout(std430, binding = 0) buffer S { float sum, mn, mx, xc, cas, negz; uint wins, negzwins;\n"
        "                                        float ssum, smn, smx, scas; uint swins; float isum; uint xseen; };\n"
        "layout(r32f, binding = 0) uniform image2D img;\n"
        "shared float sh_sum, sh_mn, sh_mx, sh_cas;\n"
        "void main() {\n"
        "  uint i = gl_LocalInvocationID.x; float v = float(i) - 20.5;\n"
        "  if (i == 0u) { sh_sum = 0.0; sh_mn = 1000.0; sh_mx = -1000.0; sh_cas = 0.0; }\n"
        "  barrier();\n"
        "  atomicAdd(sum, 1.5); atomicMin(mn, v); atomicMax(mx, v);\n"
        "  float old = atomicExchange(xc, float(i));\n"
        "  if (old >= 0.0 && old < 64.0 && old != float(i)) atomicAdd(xseen, 1u);\n"
        "  if (atomicCompSwap(cas, 0.0, float(i) + 1.0) == 0.0) atomicAdd(wins, 1u);\n"
        "  if (atomicCompSwap(negz, 0.0, 7.0) == 0.0) atomicAdd(negzwins, 1u);\n"
        "  atomicAdd(sh_sum, 0.25); atomicMin(sh_mn, v); atomicMax(sh_mx, v);\n"
        "  if (atomicCompSwap(sh_cas, 0.0, 3.0) == 0.0) atomicAdd(swins, 1u);\n"
        "  imageAtomicAdd(img, ivec2(0, 0), 0.5);\n"
        "  imageAtomicExchange(img, ivec2(1, 0), float(i));\n"
        "  barrier();\n"
        "  if (i == 0u) { ssum = sh_sum; smn = sh_mn; smx = sh_mx; scas = sh_cas; }\n"
        "}\n";
    cases++;
    if (!has_ext("GL_NV_shader_atomic_float") || !has_ext("GL_INTEL_shader_atomic_float_minmax")) {
        cases--;
        printf("SKIP fatomic (no extension)\n");
        return;
    }
    GLuint p = compute(src);
    if (!p) {
        failed++;
        printf("CASE fatomic FAIL build\n");
        return;
    }
    if (nogpu) {
        printf("CASE fatomic pass (built)\n");
        return;
    }
    union { float f[16]; uint32_t u[16]; } d;
    memset(&d, 0, sizeof d);
    d.f[1] = 1000.0f; d.f[2] = -1000.0f; d.f[3] = -1.0f; d.f[5] = -0.0f;
    GLuint buf, tex;
    glGenBuffers(1, &buf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf);
    glBufferData(GL_SHADER_STORAGE_BUFFER, sizeof d, &d, GL_STATIC_READ);
    float texels[2] = {0.25f, -1.0f};
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_R32F, 2, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 2, 1, GL_RED, GL_FLOAT, texels);
    glBindImageTexture(0, tex, 0, GL_FALSE, 0, GL_READ_WRITE, GL_R32F);
    glUseProgram(p);
    glDispatchCompute(1, 1, 1);
    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT);
    glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof d, &d);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RED, GL_FLOAT, texels);
    int bad = 0;
#define WANT(name, cond) do { if (!(cond)) { bad++; printf("  %s wrong\n", name); } } while (0)
    WANT("ssbo add", d.f[0] == 96.0f);
    WANT("ssbo min", d.f[1] == -20.5f);
    WANT("ssbo max", d.f[2] == 42.5f);
    WANT("ssbo exchange", d.f[3] >= 0.0f && d.f[3] < 64.0f && d.f[3] == (float)(int)d.f[3]);
    WANT("ssbo exchange chain", d.u[14] == 63);
    WANT("ssbo compswap", d.u[6] == 1 && d.f[4] >= 1.0f && d.f[4] <= 64.0f);
    WANT("ssbo compswap -0 == +0", d.u[7] == 1 && d.f[5] == 7.0f);
    WANT("shared add", d.f[8] == 16.0f);
    WANT("shared min", d.f[9] == -20.5f);
    WANT("shared max", d.f[10] == 42.5f);
    WANT("shared compswap", d.u[12] == 1 && d.f[11] == 3.0f);
    WANT("image add", texels[0] == 32.25f);
    WANT("image exchange", texels[1] >= 0.0f && texels[1] < 64.0f);
    if (glGetError() != GL_NO_ERROR) {
        bad++;
        printf("  GL error\n");
    }
    if (bad)
        printf("  got sum %g min %g max %g xc %g xseen %u cas %g wins %u negz %g/%u shared %g %g %g %g/%u image %g %g\n",
               d.f[0], d.f[1], d.f[2], d.f[3], d.u[14], d.f[4], d.u[6], d.f[5], d.u[7], d.f[8], d.f[9], d.f[10],
               d.f[11], d.u[12], texels[0], texels[1]);
    failed += bad != 0;
    printf("CASE fatomic %s (%d of 13 checks wrong)\n", bad ? "FAIL" : "pass", bad);
    glDeleteBuffers(1, &buf);
    glDeleteTextures(1, &tex);
    glDeleteProgram(p);
}

static GLuint program2(const char *vs, const char *fs)
{
    GLuint p = glCreateProgram();
    const char *src[2] = {vs, fs};
    GLenum type[2] = {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER};
    char log[4096];
    GLint ok = 0;
    for (int i = 0; i < 2; i++) {
        GLuint s = glCreateShader(type[i]);
        glShaderSource(s, 1, &src[i], NULL);
        glCompileShader(s);
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            glGetShaderInfoLog(s, sizeof log, NULL, log);
            printf("  compile: %s\n", log);
            return 0;
        }
        glAttachShader(p, s);
        glDeleteShader(s);
    }
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        printf("  link: %s\n", log);
        return 0;
    }
    return p;
}

static void mview(int nogpu)
{
    static const char *vs =
        "#version 460\n#extension GL_OVR_multiview2 : require\n"
        "layout(num_views = 3) in;\n"
        "out vec4 col;\n"
        "void main() {\n"
        /* a rectangle from x = -1 to the view's edge -0.75 + 0.5 * view, full height */
        "  const vec2 corner[6] = vec2[](vec2(0, 0), vec2(1, 0), vec2(0, 1), vec2(1, 0), vec2(1, 1), vec2(0, 1));\n"
        "  vec2 c = corner[gl_VertexID];\n"
        "  float edge = -0.75 + 0.5 * float(gl_ViewID_OVR);\n"
        "  gl_Position = vec4(mix(-1.0, edge, c.x), mix(-1.0, 1.0, c.y), 0.5, 1.0);\n"
        "  col = vec4(float(gl_ViewID_OVR + 1u) / 4.0, 0.0, 1.0, 1.0);\n"
        "}\n";
    static const char *fs =
        "#version 460\n#extension GL_OVR_multiview2 : require\n"
        "in vec4 col; out vec4 c;\n"
        "void main() { c = vec4(col.r, float(gl_ViewID_OVR) / 4.0, col.b, 1.0); }\n";
    cases++;
    if (!has_ext("GL_OVR_multiview2")) {
        cases--;
        printf("SKIP mview (no extension)\n");
        return;
    }
    GLuint p = program2(vs, fs);
    if (!p) {
        failed++;
        printf("CASE mview FAIL build\n");
        return;
    }
    PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC fbmv =
        (PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC)eglGetProcAddress("glFramebufferTextureMultiviewOVR");
    enum { W = 16, H = 8, L = 4 };
    GLuint tex, depth, fbo, vao;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, tex);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA8, W, H, L);
    glGenTextures(1, &depth);
    glBindTexture(GL_TEXTURE_2D_ARRAY, depth);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_DEPTH_COMPONENT24, W, H, L);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    /* layer 0 gets a marker colour first, outside the views */
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex, 0, 0);
    glClearColor(0.0f, 1.0f, 1.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    fbmv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex, 0, 1, 3);
    fbmv(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, depth, 0, 1, 3);
    int bad = 0;
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        bad++;
        printf("  framebuffer incomplete\n");
    }
    glViewport(0, 0, W, H);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glUseProgram(p);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glDisable(GL_DEPTH_TEST);
    if (nogpu) {
        printf("CASE mview pass (built and drawn, pixels not checked)\n");
        return;
    }
    uint8_t px[L][H][W][4];
    glGetTextureImage(tex, 0, GL_RGBA, GL_UNSIGNED_BYTE, sizeof px, px);
    for (int l = 0; l < L; l++) {
        for (int x = 0; x < W; x++) {
            int y = H / 2;
            const uint8_t *q = px[l][y][x];
            uint8_t want[4];
            if (l == 0) {
                want[0] = 0; want[1] = 255; want[2] = 255; want[3] = 255;
            } else {
                int v = l - 1;
                /* NDC x of the pixel centre against the view's right edge */
                float cx = -1.0f + (2.0f * x + 1.0f) / W, edge = -0.75f + 0.5f * v;
                if (cx < edge) {
                    want[0] = (uint8_t)((v + 1) * 255 / 4.0f + 0.5f); want[1] = (uint8_t)(v * 255 / 4.0f + 0.5f);
                    want[2] = 255; want[3] = 255;
                } else {
                    want[0] = want[1] = want[2] = want[3] = 0;
                }
            }
            int off = 0;
            for (int k = 0; k < 4; k++)
                off |= abs((int)q[k] - want[k]) > 1;
            if (off && bad++ < 8)
                printf("  layer %d x %d got %u,%u,%u,%u want %u,%u,%u,%u\n", l, x, q[0], q[1], q[2], q[3],
                       want[0], want[1], want[2], want[3]);
        }
    }
    if (glGetError() != GL_NO_ERROR) {
        bad++;
        printf("  GL error\n");
    }
    failed += bad != 0;
    printf("CASE mview %s (%d pixels wrong)\n", bad ? "FAIL" : "pass", bad);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
    glDeleteTextures(1, &depth);
    glDeleteVertexArrays(1, &vao);
    glDeleteProgram(p);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static GLuint programn(const char *const *src, const GLenum *type, int n)
{
    GLuint p = glCreateProgram();
    char log[4096];
    GLint ok = 0;
    for (int i = 0; i < n; i++) {
        GLuint s = glCreateShader(type[i]);
        glShaderSource(s, 1, &src[i], NULL);
        glCompileShader(s);
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            glGetShaderInfoLog(s, sizeof log, NULL, log);
            printf("  compile (stage %d): %.300s\n", i, log);
            glDeleteProgram(p);
            return 0;
        }
        glAttachShader(p, s);
        glDeleteShader(s);
    }
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        printf("  link: %.300s\n", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

static const char *ballot_snippet[] = {
    /* the five mask variables, as the CTS writes them */
    "uint64_t mask = 0; for (uint i = 0; i < gl_SubGroupSizeARB; ++i) if (i == gl_SubGroupInvocationARB) mask |= 1ul << i;\n"
    "ok = (gl_SubGroupEqMaskARB ^ mask) == 0ul;\n",
    "uint64_t mask = 0; for (uint i = 0; i < gl_SubGroupSizeARB; ++i) if (i >= gl_SubGroupInvocationARB) mask |= 1ul << i;\n"
    "ok = (gl_SubGroupGeMaskARB ^ mask) == 0ul;\n",
    "uint64_t mask = 0; for (uint i = 0; i < gl_SubGroupSizeARB; ++i) if (i > gl_SubGroupInvocationARB) mask |= 1ul << i;\n"
    "ok = (gl_SubGroupGtMaskARB ^ mask) == 0ul;\n",
    "uint64_t mask = 0; for (uint i = 0; i < gl_SubGroupSizeARB; ++i) if (i <= gl_SubGroupInvocationARB) mask |= 1ul << i;\n"
    "ok = (gl_SubGroupLeMaskARB ^ mask) == 0ul;\n",
    "uint64_t mask = 0; for (uint i = 0; i < gl_SubGroupSizeARB; ++i) if (i < gl_SubGroupInvocationARB) mask |= 1ul << i;\n"
    "ok = (gl_SubGroupLtMaskARB ^ mask) == 0ul;\n",
    "ok = ballotARB(false) == 0ul;\n",
    "uint64_t r = ballotARB(true); ok = r != 0ul && (r & (1ul << gl_SubGroupInvocationARB)) != 0ul;\n",
    "bool q = (gl_SubGroupInvocationARB % 2) == 0u; uint64_t r = ballotARB(q); ok = !q || r != 0ul;\n",
    /* readInvocationARB of every active lane, readFirstInvocationARB */
    "uint64_t m = ballotARB(true); uint d = gl_SubGroupInvocationARB * 7u + 3u; ok = true;\n"
    "for (uint i = 0; i < gl_SubGroupSizeARB; i++) if ((m & (1ul << i)) != 0ul && readInvocationARB(d, i) != i * 7u + 3u) ok = false;\n",
    "uint64_t m = ballotARB(true); uint f = findLSB(uint(m)); if (f == ~0u) f = 32u + findLSB(uint(m >> 32));\n"
    "ok = readFirstInvocationARB(gl_SubGroupInvocationARB * 5u) == f * 5u;\n",
};
static const char *ballot_name[] = {"eq", "ge", "gt", "le", "lt", "false", "true", "mixed", "read", "readfirst"};

static void ballot(int nogpu)
{
    if (!has_ext("GL_ARB_shader_ballot")) {
        printf("SKIP ballot (no extension)\n");
        return;
    }
    static const char *stage[] = {"vs", "tcs", "tes", "gs", "fs", "cs"};
    const char *head = "#version 450\n#extension GL_ARB_shader_ballot : require\n#extension GL_ARB_gpu_shader_int64 : require\n";
    enum { W = 32 };
    GLuint tex, fbo, vao, buf;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, W);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &buf);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
    glBufferData(GL_SHADER_STORAGE_BUFFER, 4 * 256, NULL, GL_DYNAMIC_READ);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf);
    glViewport(0, 0, W, W);
    int bad = 0;
    char failures[512] = "";
    for (int st = 0; st < 6; st++)
        for (unsigned k = 0; k < sizeof ballot_snippet / sizeof *ballot_snippet; k++) {
            char src[6][4096];
            const char *test = ballot_snippet[k];
            /* quad from gl_VertexID; stage under test computes ok, later stages pass it on */
            snprintf(src[0], sizeof src[0], "%s"
                "flat out uint v;\n"
                "void main() { vec2 c = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
                "  gl_Position = vec4(c * 2.0 - 1.0, 0, 1); bool ok = true;\n%s v = ok ? 1u : 0u; }\n",
                head, st == 0 ? test : "");
            snprintf(src[1], sizeof src[1], "%s"
                "layout(vertices = 4) out; flat in uint v[]; flat out uint t[];\n"
                "void main() { bool ok = true;\n%s"
                "  t[gl_InvocationID] = v[gl_InvocationID] & (ok ? 1u : 0u);\n"
                "  gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position;\n"
                "  gl_TessLevelOuter[0] = gl_TessLevelOuter[1] = gl_TessLevelOuter[2] = gl_TessLevelOuter[3] = 2.0;\n"
                "  gl_TessLevelInner[0] = gl_TessLevelInner[1] = 2.0; }\n",
                head, st == 1 ? test : "");
            snprintf(src[2], sizeof src[2], "%s"
                "layout(quads) in; flat in uint t[]; flat out uint v;\n"
                "void main() { vec2 c = gl_TessCoord.xy; bool ok = true;\n%s"
                "  gl_Position = mix(mix(gl_in[0].gl_Position, gl_in[1].gl_Position, c.x),\n"
                "                    mix(gl_in[2].gl_Position, gl_in[3].gl_Position, c.x), c.y);\n"
                "  v = t[0] & t[1] & t[2] & t[3] & (ok ? 1u : 0u); }\n",
                head, st == 2 ? test : "");
            snprintf(src[3], sizeof src[3], "%s"
                "layout(triangles) in; layout(triangle_strip, max_vertices = 3) out; flat in uint v[]; flat out uint g;\n"
                "void main() { bool ok = true;\n%s"
                "  for (int i = 0; i < 3; i++) { gl_Position = gl_in[i].gl_Position; g = v[0] & v[1] & v[2] & (ok ? 1u : 0u); EmitVertex(); } }\n",
                head, st == 3 ? test : "");
            const char *in = st == 3 ? "g" : "v";
            snprintf(src[4], sizeof src[4], "%s"
                "flat in uint %s; out vec4 c;\n"
                "void main() { bool ok = true;\n%s c = vec4(float(%s & (ok ? 1u : 0u)), 0, 0, 1); }\n",
                head, in, st == 4 ? test : "", in);
            snprintf(src[5], sizeof src[5], "%s"
                "layout(local_size_x = 64) in; layout(std430, binding = 0) buffer B { uint res[]; };\n"
                "void main() { bool ok = true;\n%s res[gl_GlobalInvocationID.x] = ok ? 1u : 0u; }\n",
                head, test);
            GLuint p;
            int ninv = W * W;
            if (st == 5) {
                const char *cs[1] = {src[5]};
                GLenum ty[1] = {GL_COMPUTE_SHADER};
                p = programn(cs, ty, 1);
            } else {
                const char *sv[5];
                GLenum ty[5];
                int n = 0;
                sv[n] = src[0]; ty[n++] = GL_VERTEX_SHADER;
                if (st == 1 || st == 2) {
                    sv[n] = src[1]; ty[n++] = GL_TESS_CONTROL_SHADER;
                    sv[n] = src[2]; ty[n++] = GL_TESS_EVALUATION_SHADER;
                }
                if (st == 3) { sv[n] = src[3]; ty[n++] = GL_GEOMETRY_SHADER; }
                sv[n] = src[4]; ty[n++] = GL_FRAGMENT_SHADER;
                p = programn(sv, ty, n);
            }
            if (!p) {
                bad++;
                snprintf(failures + strlen(failures), sizeof failures - strlen(failures), " %s.%s(build)",
                         stage[st], ballot_name[k]);
                continue;
            }
            glUseProgram(p);
            if (st == 5) {
                ninv = 256;
                glDispatchCompute(4, 1, 1);
                glMemoryBarrier(GL_ALL_BARRIER_BITS);
            } else {
                glClearColor(0.5, 0, 0, 1);
                glClear(GL_COLOR_BUFFER_BIT);
                if (st == 1 || st == 2) {
                    glPatchParameteri(GL_PATCH_VERTICES, 4);
                    glDrawArrays(GL_PATCHES, 0, 4);
                } else {
                    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                }
            }
            int wrong = 0;
            if (!nogpu) {
                if (st == 5) {
                    uint32_t r[256];
                    glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof r, r);
                    for (int i = 0; i < 256; i++)
                        wrong += r[i] != 1;
                } else {
                    uint8_t px[W * W * 4];
                    glReadPixels(0, 0, W, W, GL_RGBA, GL_UNSIGNED_BYTE, px);
                    for (int i = 0; i < W * W; i++)
                        wrong += px[4 * i] != 255;
                }
            }
            if (wrong || glGetError()) {
                bad++;
                snprintf(failures + strlen(failures), sizeof failures - strlen(failures), " %s.%s(%d/%d)",
                         stage[st], ballot_name[k], wrong, ninv);
            }
            glDeleteProgram(p);
        }
    cases++;
    failed += bad != 0;
    printf("CASE ballot %s (%d of 60 wrong%s%s)%s\n", bad ? "FAIL" : "pass", bad, bad ? ":" : "", failures,
           nogpu ? " (built, pixels not checked)" : "");
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
    glDeleteBuffers(1, &buf);
    glDeleteVertexArrays(1, &vao);
}

static GLuint separable(GLenum type, const char *src, const char *varying)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLuint p = glCreateProgram();
    glProgramParameteri(p, GL_PROGRAM_SEPARABLE, GL_TRUE);
    glAttachShader(p, s);
    if (varying)
        glTransformFeedbackVaryings(p, 1, &varying, GL_INTERLEAVED_ATTRIBS);
    glLinkProgram(p);
    glDeleteShader(s);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        printf("  link: %.300s\n", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

static void septf(int nogpu)
{
    static const char *vs = "#version 450\nflat out highp int o_vert;\nout gl_PerVertex { vec4 gl_Position; };\n"
        "void main() { o_vert = 1; gl_Position = vec4(1, 0, 0, 1); }\n";
    static const char *tcs = "#version 450\nlayout(vertices = 1) out;\nflat in highp int o_vert[];\n"
        "out gl_PerVertex { vec4 gl_Position; } gl_out[];\n"
        "void main() { gl_TessLevelInner[0] = 1.0; gl_TessLevelInner[1] = 1.0;\n"
        "  gl_TessLevelOuter[0] = 1.0; gl_TessLevelOuter[1] = 1.0; gl_TessLevelOuter[2] = 1.0; gl_TessLevelOuter[3] = 1.0; }\n";
    static const char *tes = "#version 450\nlayout (triangles, point_mode) in;\nflat out highp int o_tess;\n"
        "out gl_PerVertex { vec4 gl_Position; };\n"
        "void main() { o_tess = 2; gl_Position = vec4(gl_TessCoord.xy * 2.0 - 1.0, 0.0, 1.0); }\n";
    static const char *gs = "#version 450\nlayout (points) in;\nlayout (points, max_vertices = 3) out;\n"
        "out gl_PerVertex { vec4 gl_Position; };\nflat in highp int o_vert[];\nflat out highp int o_geom;\n"
        "void main() { o_geom = 3; gl_Position = vec4(-1, -1, 0, 1); EmitVertex();\n"
        "  o_geom = 3; gl_Position = vec4(-1, 1, 0, 1); EmitVertex();\n"
        "  o_geom = 3; gl_Position = vec4(1, -1, 0, 1); EmitVertex(); }\n";
    int bad = 0;
    glUseProgram(0); /* a program in use overrides the pipeline */
    /* surfaceless: draws need a framebuffer even with rasterizer discard */
    GLuint rbo, fbo;
    glGenRenderbuffers(1, &rbo);
    glBindRenderbuffer(GL_RENDERBUFFER, rbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 16, 16);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rbo);
    for (int tc = 0; tc < 2; tc++) {
        GLuint pv = separable(GL_VERTEX_SHADER, vs, "o_vert");
        GLuint pt = tc ? separable(GL_TESS_CONTROL_SHADER, tcs, NULL) : 0;
        GLuint pe = tc ? separable(GL_TESS_EVALUATION_SHADER, tes, "o_tess") : 0;
        GLuint pg = tc ? 0 : separable(GL_GEOMETRY_SHADER, gs, "o_geom");
        const int want = tc ? 2 : 3;
        GLuint pipe, buf, vao, q;
        glGenProgramPipelines(1, &pipe);
        glBindProgramPipeline(pipe);
        glUseProgramStages(pipe, GL_VERTEX_SHADER_BIT, pv);
        if (tc) {
            glUseProgramStages(pipe, GL_TESS_CONTROL_SHADER_BIT, pt);
            glUseProgramStages(pipe, GL_TESS_EVALUATION_SHADER_BIT, pe);
        } else {
            glUseProgramStages(pipe, GL_GEOMETRY_SHADER_BIT, pg);
        }
        glGenBuffers(1, &buf);
        glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, buf);
        int32_t init[25];
        for (int i = 0; i < 25; i++) init[i] = -7;
        glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, 100, init, GL_DYNAMIC_COPY);
        glBindBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, buf, 0, 100);
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glGenQueries(1, &q);
        glEnable(GL_RASTERIZER_DISCARD);
        glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN, q);
        glBeginTransformFeedback(GL_POINTS);
        glPatchParameteri(GL_PATCH_VERTICES, 1);
        glDrawArrays(tc ? GL_PATCHES : GL_POINTS, 0, 1);
        glEndTransformFeedback();
        glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
        glDisable(GL_RASTERIZER_DISCARD);
        GLuint written = 0;
        glGetQueryObjectuiv(q, GL_QUERY_RESULT, &written);
        int32_t got[25];
        glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 100, got);
        int wrong = !written;
        for (GLuint i = 0; i < written && i < 25; i++)
            wrong += got[i] != want;
        if (nogpu)
            wrong = 0;
        bad += wrong != 0;
        printf("  septf.%s written=%u words=%d,%d,%d,%d,%d want %d%s\n", tc ? "tess" : "geometry", written,
               got[0], got[1], got[2], got[3], got[4], want, wrong ? " WRONG" : "");
        glBindProgramPipeline(0);
        glDeleteProgramPipelines(1, &pipe);
        glDeleteBuffers(1, &buf);
        glDeleteVertexArrays(1, &vao);
        glDeleteQueries(1, &q);
        glDeleteProgram(pv);
        if (pt) glDeleteProgram(pt);
        if (pe) glDeleteProgram(pe);
        if (pg) glDeleteProgram(pg);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteRenderbuffers(1, &rbo);
    cases++;
    failed += bad != 0;
    printf("CASE septf %s (%d of 2 wrong)%s\n", bad ? "FAIL" : "pass", bad, nogpu ? " (built, values not checked)" : "");
}

static GLuint tfprogram(const char *vs, const char *gs, const char *const *vary, int n)
{
    const char *src[] = {vs, gs};
    const GLenum type[] = {GL_VERTEX_SHADER, GL_GEOMETRY_SHADER};
    GLuint p = glCreateProgram();
    char log[2048];
    GLint ok = 0;
    for (int i = 0; i < 2; i++) {
        GLuint sh = glCreateShader(type[i]);
        glShaderSource(sh, 1, &src[i], NULL);
        glCompileShader(sh);
        glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            glGetShaderInfoLog(sh, sizeof log, NULL, log);
            printf("  compile (stage %d): %.300s\n", i, log);
            glDeleteProgram(p);
            return 0;
        }
        glAttachShader(p, sh);
        glDeleteShader(sh);
    }
    glTransformFeedbackVaryings(p, n, vary, GL_INTERLEAVED_ATTRIBS);
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        printf("  link: %.300s\n", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

static void tfgap(int nogpu)
{
    static const char *vs = "#version 450\nlayout(location = 0) in vec4 a;\nout vec4 v;\n"
        "void main() { v = a; gl_Position = a; }\n";
    /* As KHR-GL46.transform_feedback3.multiple_streams: per input point, one vertex
     * on stream 0 (v * 0.1, negated .w) and one on stream 1 (the opposite signs). */
    static const char *gs2 = "#version 450\nlayout(points) in;\n"
        "layout(points, max_vertices = 2) out;\nin vec4 v[];\n"
        "layout(stream = 0) out vec4 pos0;\nlayout(stream = 1) out vec4 pos1;\n"
        "void main() {\n"
        "  pos0 = v[0] * vec4(0.1, 0.2, 0.3, -0.4); gl_Position = v[0]; EmitStreamVertex(0); EndStreamPrimitive(0);\n"
        "  pos1 = v[0] * vec4(-0.1, -0.2, -0.3, 0.4); EmitStreamVertex(1); EndStreamPrimitive(1); }\n";
    static const char *vary2[] = {"pos0", "gl_SkipComponents4", "gl_NextBuffer",
                                  "gl_SkipComponents4", "pos1"};
    /* One stream: [skip1, x, skip2, y.xy, skip3] = 9 words per vertex. */
    static const char *gs1 = "#version 450\nlayout(points) in;\n"
        "layout(points, max_vertices = 1) out;\nin vec4 v[];\nout float x;\nout vec2 y;\n"
        "void main() { x = v[0].x + 100.0; y = v[0].yz + vec2(200.0, 300.0);\n"
        "  gl_Position = v[0]; EmitVertex(); EndPrimitive(); }\n";
    static const char *vary1[] = {"gl_SkipComponents1", "x", "gl_SkipComponents2", "y",
                                  "gl_SkipComponents3"};
    static const float pts[12] = {-1, -1, -1, 1, 1, -1, -2, 1, -1, 1, -3, 1};
    const float sentinel = -77.0f;
    int bad = 0;

    GLuint rbo, fbo, vao, vbo;
    glGenRenderbuffers(1, &rbo);
    glBindRenderbuffer(GL_RENDERBUFFER, rbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 16, 16);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rbo);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof pts, pts, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, 0);
    glEnableVertexAttribArray(0);

    for (int which = 0; which < 2; which++) {
        const int words = which ? 9 : 8;
        GLuint p = which ? tfprogram(vs, gs1, vary1, 5) : tfprogram(vs, gs2, vary2, 5);
        if (!p) {
            bad++;
            continue;
        }
        glUseProgram(p);
        float init[27], got[27], want[27];
        for (int i = 0; i < 3 * words; i++)
            init[i] = want[i] = sentinel;
        for (int r = 0; r < 3; r++) {
            const float *a = &pts[4 * r];
            if (!which) {
                const float m0[4] = {0.1f, 0.2f, 0.3f, -0.4f};
                for (int c = 0; c < 4; c++) {
                    want[8 * r + c] = a[c] * m0[c];
                    want[8 * r + 4 + c] = a[c] * -m0[c];
                }
            } else {
                want[9 * r + 1] = a[0] + 100.0f;
                want[9 * r + 4] = a[1] + 200.0f;
                want[9 * r + 5] = a[2] + 300.0f;
            }
        }
        GLuint buf, q;
        glGenBuffers(1, &buf);
        glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, buf);
        glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, 4 * 3 * words, init, GL_DYNAMIC_COPY);
        glBindBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, buf, 0, 4 * 3 * words);
        if (!which)
            glBindBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 1, buf, 0, 4 * 3 * words);
        glGenQueries(1, &q);
        glEnable(GL_RASTERIZER_DISCARD);
        glBeginQueryIndexed(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN, 0, q);
        glBeginTransformFeedback(GL_POINTS);
        glDrawArrays(GL_POINTS, 0, 3);
        glEndTransformFeedback();
        glEndQueryIndexed(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN, 0);
        glDisable(GL_RASTERIZER_DISCARD);
        GLuint written = 0;
        glGetQueryObjectuiv(q, GL_QUERY_RESULT, &written);
        glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 4 * 3 * words, got);
        int wrong = written != 3;
        for (int i = 0; i < 3 * words; i++) {
            const float d = got[i] - want[i];
            if (d > 1e-5f || d < -1e-5f) {
                if (!nogpu && wrong < 6)
                    printf("  tfgap.%s word %d got %g want %g%s\n", which ? "skips" : "streams",
                           i, got[i], want[i], want[i] == sentinel ? " (skipped word)" : "");
                wrong++;
            }
        }
        if (glGetError() != GL_NO_ERROR) {
            printf("  tfgap.%s GL error\n", which ? "skips" : "streams");
            wrong++;
        }
        if (nogpu)
            wrong = 0;
        bad += wrong != 0;
        printf("  tfgap.%s written=%u%s\n", which ? "skips" : "streams", written, wrong ? " WRONG" : "");
        glUseProgram(0);
        glDeleteQueries(1, &q);
        glDeleteBuffers(1, &buf);
        glDeleteProgram(p);
    }
    glDeleteBuffers(1, &vbo);
    glDeleteVertexArrays(1, &vao);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteRenderbuffers(1, &rbo);
    cases++;
    failed += bad != 0;
    printf("CASE tfgap %s (%d of 2 wrong)%s\n", bad ? "FAIL" : "pass", bad,
           nogpu ? " (built and drawn, values not checked)" : "");
}

static void vpswz(int nogpu)
{
    if (!has_ext("GL_NV_viewport_swizzle")) {
        printf("SKIP vpswz (no extension)\n");
        return;
    }
    typedef void (*swz_proc)(GLuint, GLenum, GLenum, GLenum, GLenum);
    swz_proc swz = (swz_proc)eglGetProcAddress("glViewportSwizzleNV");
    static const char *vs = "#version 450\nvoid main() { vec2 c = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
        "  gl_Position = vec4(-1.0 + 0.5 * c.x, c.y * 2.0 - 1.0, 0, 1); }\n";
    static const char *fs = "#version 450\nout vec4 c; void main() { c = vec4(1, 0, 0, 1); }\n";
    static const char *gs = "#version 450\nlayout(triangles) in; layout(triangle_strip, max_vertices = 3) out;\n"
        "void main() { for (int i = 0; i < 3; i++) { gl_ViewportIndex = 1; gl_Position = gl_in[i].gl_Position; EmitVertex(); } }\n";
    const GLenum PX = 0x9350, NX = 0x9351, PY = 0x9352, PZ = 0x9354, PW = 0x9356;
    GLuint p = program2(vs, fs);
    const char *src3[3] = {vs, gs, fs};
    const GLenum ty3[3] = {GL_VERTEX_SHADER, GL_GEOMETRY_SHADER, GL_FRAGMENT_SHADER};
    GLuint pg = programn(src3, ty3, 3);
    enum { W = 64 };
    GLuint tex, fbo, vao;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, W);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    int bad = !p || !pg;
    char why[256] = "";
    for (int t = 0; t < 3 && p && pg; t++) {
        glViewportIndexedf(0, 0, 0, W, W);
        glViewportIndexedf(1, 0, 0, W, W);
        swz(0, PX, PY, PZ, PW);
        swz(1, PX, PY, PZ, PW);
        if (t == 0) swz(0, NX, PY, PZ, PW);
        if (t == 1) swz(0, PY, PX, PZ, PW);
        if (t == 2) { swz(0, PY, PX, PZ, PW); swz(1, NX, PY, PZ, PW); }
        glUseProgram(t == 2 ? pg : p);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        uint8_t px[W * W * 4];
        glReadPixels(0, 0, W, W, GL_RGBA, GL_UNSIGNED_BYTE, px);
        int wrong = 0;
        for (int y = 0; y < W && !nogpu; y++)
            for (int x = 0; x < W; x++) {
                const int lit = px[4 * (y * W + x)] > 127;
                const int want = t == 1 ? y < W / 4 : x >= 3 * W / 4;
                wrong += lit != want;
            }
        if (wrong) {
            bad++;
            snprintf(why + strlen(why), sizeof why - strlen(why), " draw%d:%d/%d", t, wrong, W * W);
        }
    }
    swz(0, PX, PY, PZ, PW);
    swz(1, PX, PY, PZ, PW);
    if (glGetError()) {
        bad++;
        strcat(why, " GL error");
    }
    cases++;
    failed += bad != 0;
    printf("CASE vpswz %s (%d problems%s)%s\n", bad ? "FAIL" : "pass", bad, why,
           nogpu ? " (built and drawn, pixels not checked)" : "");
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
    glDeleteVertexArrays(1, &vao);
    if (p) glDeleteProgram(p);
    if (pg) glDeleteProgram(pg);
}

static void teslayer(int nogpu)
{
    if (!has_ext("GL_ARB_shader_viewport_layer_array")) {
        printf("SKIP teslayer (no extension)\n");
        return;
    }
    static const char *vs = "#version 450\nvoid main() { vec2 c = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
        "  gl_Position = vec4(c * 2.0 - 1.0, 0, 1); }\n";
    static const char *tcs = "#version 450\nlayout(vertices = 4) out;\n"
        "void main() { gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position;\n"
        "  gl_TessLevelOuter[0] = gl_TessLevelOuter[1] = gl_TessLevelOuter[2] = gl_TessLevelOuter[3] = 1.0;\n"
        "  gl_TessLevelInner[0] = gl_TessLevelInner[1] = 1.0; }\n";
    static const char *tes = "#version 450\n#extension GL_ARB_shader_viewport_layer_array : require\n"
        "layout(quads) in;\n"
        "void main() { vec2 c = gl_TessCoord.xy;\n"
        "  gl_Position = mix(mix(gl_in[0].gl_Position, gl_in[1].gl_Position, c.x),\n"
        "                    mix(gl_in[2].gl_Position, gl_in[3].gl_Position, c.x), c.y);\n"
        "  gl_Layer = 2; gl_ViewportIndex = 1; }\n";
    static const char *fs = "#version 450\nout vec4 c; void main() { c = vec4(1, 0, 0, 1); }\n";
    const char *src[4] = {vs, tcs, tes, fs};
    const GLenum ty[4] = {GL_VERTEX_SHADER, GL_TESS_CONTROL_SHADER, GL_TESS_EVALUATION_SHADER, GL_FRAGMENT_SHADER};
    GLuint p = programn(src, ty, 4);
    enum { W = 32, L = 4 };
    GLuint tex, fbo, vao;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, tex);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA8, W, W, L);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex, 0);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    int bad = !p, wrong = 0;
    if (p) {
        glUseProgram(p);
        glViewportIndexedf(0, 0, 0, W, W);
        glViewportIndexedf(1, W / 2, 0, W / 2, W);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glPatchParameteri(GL_PATCH_VERTICES, 4);
        glDrawArrays(GL_PATCHES, 0, 4);
        glViewport(0, 0, W, W);
        if (!nogpu) {
            uint8_t px[L][W * W * 4];
            glGetTexImage(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
            for (int l = 0; l < L; l++)
                for (int i = 0; i < W * W; i++) {
                    const int lit = px[l][4 * i] > 127, want = l == 2 && i % W >= W / 2;
                    wrong += lit != want;
                }
        }
        bad += wrong != 0 || glGetError() != GL_NO_ERROR;
        glDeleteProgram(p);
    }
    cases++;
    failed += bad != 0;
    printf("CASE teslayer %s (%d of %d texels wrong)%s\n", bad ? "FAIL" : "pass", wrong, L * W * W,
           nogpu ? " (built and drawn, pixels not checked)" : "");
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
    glDeleteVertexArrays(1, &vao);
}

static void csderiv(int nogpu)
{
    if (!has_ext("GL_NV_compute_shader_derivatives")) {
        printf("SKIP csderiv (no extension)\n");
        return;
    }
    /* 16x16 texture, levels 0..4; level L is (L*50, 0, 0) */
    GLuint tex, buf;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexStorage2D(GL_TEXTURE_2D, 5, GL_RGBA8, 16, 16);
    for (int l = 0; l < 5; l++) {
        int w = 16 >> l;
        uint8_t px[16 * 16 * 4];
        for (int i = 0; i < w * w; i++) {
            px[4 * i] = l * 50; px[4 * i + 1] = 0; px[4 * i + 2] = 0; px[4 * i + 3] = 255;
        }
        glTexSubImage2D(GL_TEXTURE_2D, l, 0, 0, w, w, GL_RGBA, GL_UNSIGNED_BYTE, px);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glActiveTexture(GL_TEXTURE0);
    glGenBuffers(1, &buf);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
    glBufferData(GL_SHADER_STORAGE_BUFFER, 4 * 64 * 3, NULL, GL_DYNAMIC_READ);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf);
    int bad = 0;
    char why[200] = "";
    for (int mode = 0; mode < 2; mode++) {
        char src[2048];
        /* u advances 4 texels (of 16) per step in x and y: LOD 2 */
        snprintf(src, sizeof src,
            "#version 450\n#extension GL_NV_compute_shader_derivatives : require\n"
            "layout(%s) in;\n"
            "layout(local_size_x = %d, local_size_y = %d) in;\n"
            "layout(std430, binding = 0) buffer B { float r[]; };\n"
            "layout(binding = 0) uniform sampler2D s;\n"
            "void main() { uvec2 q = %s;\n"
            "  float fx = float(q.x) * 3.0 + float(q.y), fy = float(q.y) * 5.0 + float(q.x) * 2.0;\n"
            "  uint i = gl_LocalInvocationIndex;\n"
            "  r[3u * i] = dFdx(fx); r[3u * i + 1u] = dFdy(fy);\n"
            "  r[3u * i + 2u] = texture(s, vec2(q) * 0.25).r * 255.0; }\n",
            mode ? "derivative_group_linearNV" : "derivative_group_quadsNV",
            mode ? 64 : 8, mode ? 1 : 8,
            /* linear: quad position from the index, as the extension defines it */
            mode ? "uvec2((gl_LocalInvocationIndex & 1u) + 2u * (gl_LocalInvocationIndex >> 2), (gl_LocalInvocationIndex >> 1) & 1u)"
                 : "gl_LocalInvocationID.xy");
        GLuint p = compute(src);
        if (!p) {
            bad++;
            strcat(why, mode ? " linear(build)" : " quads(build)");
            continue;
        }
        glUseProgram(p);
        glDispatchCompute(1, 1, 1);
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
        float r[64 * 3];
        glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof r, r);
        int wrong = 0;
        for (int i = 0; i < 64 && !nogpu; i++)
            wrong += fabsf(r[3 * i] - 3.0f) > 0.01f || fabsf(r[3 * i + 1] - 5.0f) > 0.01f ||
                     fabsf(r[3 * i + 2] - 100.0f) > 1.5f;
        if (wrong) {
            bad++;
            snprintf(why + strlen(why), sizeof why - strlen(why), " %s:%d/64 (first %g %g %g)",
                     mode ? "linear" : "quads", wrong, r[0], r[1], r[2]);
        }
        glDeleteProgram(p);
    }
    cases++;
    failed += bad != 0;
    printf("CASE csderiv %s (%d problems%s)%s\n", bad ? "FAIL" : "pass", bad, why,
           nogpu ? " (built, values not checked)" : "");
    glDeleteTextures(1, &tex);
    glDeleteBuffers(1, &buf);
}

static float half_to_float(uint16_t h)
{
    int e = (h >> 10) & 31, m = h & 1023;
    float v = e ? ldexpf(1.0f + m / 1024.0f, e - 15) : ldexpf(m / 1024.0f, -14);
    return (h & 0x8000) ? -v : v;
}

static void half(int nogpu)
{
    if (!has_ext("GL_AMD_gpu_shader_half_float")) {
        printf("SKIP half (no extension)\n");
        return;
    }
    static const char *vs =
        "#version 450\n#extension GL_AMD_gpu_shader_half_float : require\n"
        /* Mesa's GLSL front end takes no float16_t vertex inputs (any driver) */
        "layout(location = 0) in float a32;\n"
        "out f16vec4 col; flat out f16vec2 fl;\n"
        "void main() {\n"
        "  const vec2 corner[6] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(-1,1), vec2(1,-1), vec2(1,1), vec2(-1,1));\n"
        "  gl_Position = vec4(corner[gl_VertexID], 0.5, 1.0);\n"
        "  float16_t h = float16_t(a32) * 0.5hf + 0.125hf;\n"          /* a = 0.5 -> 0.375 */
        "  col = f16vec4(h, max(h, 0.25hf) * 2.0hf, abs(-h) - 0.125hf, 1.0hf);\n"
        "  fl = f16vec2(sqrt(float16_t(0.25)), float16_t(0.75)); }\n";
    static const char *fs =
        "#version 450\n#extension GL_AMD_gpu_shader_half_float : require\n"
        "layout(std140, binding = 0) uniform U { float16_t k; };\n"
        "in f16vec4 col; flat in f16vec2 fl; out vec4 o;\n"
        "void main() { o = vec4(col.r, col.g * k, col.b + fl.x * 0.25hf, fl.y); }\n";
    static const char *cs =
        "#version 450\n#extension GL_AMD_gpu_shader_half_float : require\n"
        "layout(local_size_x = 8) in;\n"
        "layout(std430, binding = 0) buffer B { float16_t r[]; };\n"
        "void main() { float16_t x = float16_t(gl_LocalInvocationIndex);\n"
        "  r[gl_LocalInvocationIndex] = x * 0.5hf + 1.0hf; }\n";
    cases++;
    int bad = 0;
    char why[200] = "";
    GLuint p = program2(vs, fs);
    if (!p) {
        bad++;
        strcat(why, " draw(build)");
    } else {
        enum { W = 8, H = 8 };
        GLuint rb, fbo, vao, vb, ub;
        glGenRenderbuffers(1, &rb);
        glBindRenderbuffer(GL_RENDERBUFFER, rb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, W, H);
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
        glViewport(0, 0, W, H);
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        uint16_t av[6] = {0x3800, 0x3800, 0x3800, 0x3800, 0x3800, 0x3800}; /* 0.5 */
        glGenBuffers(1, &vb);
        glBindBuffer(GL_ARRAY_BUFFER, vb);
        glBufferData(GL_ARRAY_BUFFER, sizeof av, av, GL_STATIC_DRAW);
        glVertexAttribPointer(0, 1, GL_HALF_FLOAT, GL_FALSE, 0, 0);
        glEnableVertexAttribArray(0);
        uint16_t ud[8] = {0x3800}; /* k = 0.5 */
        glGenBuffers(1, &ub);
        glBindBuffer(GL_UNIFORM_BUFFER, ub);
        glBufferData(GL_UNIFORM_BUFFER, sizeof ud, ud, GL_STATIC_DRAW);
        glBindBufferBase(GL_UNIFORM_BUFFER, 0, ub);
        glUseProgram(p);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        if (glGetError()) { bad++; strcat(why, " draw(GL error)"); }
        uint8_t px[W * H * 4];
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
        /* r 0.375, g 0.75 * 0.5 = 0.375, b 0.25 + 0.125 = 0.375, a 0.75 */
        const int want[4] = {96, 96, 96, 191};
        int wrong = 0;
        for (int i = 0; i < W * H && !nogpu; i++)
            for (int c = 0; c < 4; c++)
                wrong += abs(px[4 * i + c] - want[c]) > 2;
        if (wrong) {
            bad++;
            snprintf(why + strlen(why), sizeof why - strlen(why), " draw:%d (first %d %d %d %d)",
                     wrong, px[0], px[1], px[2], px[3]);
        }
        glUseProgram(0);
        glDeleteProgram(p);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &fbo);
        glDeleteRenderbuffers(1, &rb);
        glDeleteBuffers(1, &vb);
        glDeleteBuffers(1, &ub);
        glDeleteVertexArrays(1, &vao);
    }
    GLuint c = compute(cs);
    if (!c) {
        bad++;
        strcat(why, " compute(build)");
    } else {
        GLuint b;
        uint16_t r[8] = {0};
        glGenBuffers(1, &b);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, b);
        glBufferData(GL_SHADER_STORAGE_BUFFER, sizeof r, r, GL_DYNAMIC_READ);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, b);
        glUseProgram(c);
        glDispatchCompute(1, 1, 1);
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
        glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof r, r);
        int wrong = 0;
        for (int i = 0; i < 8 && !nogpu; i++)
            wrong += half_to_float(r[i]) != i * 0.5f + 1.0f;
        if (wrong) {
            bad++;
            snprintf(why + strlen(why), sizeof why - strlen(why), " compute:%d/8 (first %g %g)",
                     wrong, half_to_float(r[0]), half_to_float(r[1]));
        }
        glUseProgram(0);
        glDeleteProgram(c);
        glDeleteBuffers(1, &b);
    }
    failed += bad != 0;
    printf("CASE half %s (%d problems%s)%s\n", bad ? "FAIL" : "pass", bad, why,
           nogpu ? " (built, values not checked)" : "");
}

/* Draw a 4x4 (or w x h) texture 1:1 into an RGBA8 renderbuffer and read it back. */
static int draw_texture(GLuint tex, int w, int h, int es, uint8_t *px)
{
    static const char *vs_gl = "#version 330\nvoid main() { vec2 c = vec2(gl_VertexID & 1, gl_VertexID >> 1);"
                               " gl_Position = vec4(c * 4.0 - 1.0, 0, 1); }\n";
    static const char *fs_gl = "#version 330\nuniform sampler2D s; out vec4 o;"
                               " void main() { o = texelFetch(s, ivec2(gl_FragCoord.xy), 0); }\n";
    static const char *vs_es = "#version 320 es\nvoid main() { vec2 c = vec2(gl_VertexID & 1, gl_VertexID >> 1);"
                               " gl_Position = vec4(c * 4.0 - 1.0, 0, 1); }\n";
    static const char *fs_es = "#version 320 es\nprecision highp float; uniform highp sampler2D s; out vec4 o;"
                               " void main() { o = texelFetch(s, ivec2(gl_FragCoord.xy), 0); }\n";
    GLuint p = program2(es ? vs_es : vs_gl, es ? fs_es : fs_gl);
    if (!p)
        return 0;
    GLuint rb, fbo, vao;
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    glViewport(0, 0, w, h);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glUseProgram(p);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    int ok = !glGetError();
    glUseProgram(0);
    glDeleteProgram(p);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteRenderbuffers(1, &rb);
    glDeleteVertexArrays(1, &vao);
    return ok;
}

static void cfmt(EGLDisplay dpy, EGLContext gl, int nogpu)
{
    int bad = 0, ran = 0;
    char why[300] = "";
    /* FXT1 in the core context */
    if (has_ext("GL_3DFX_texture_compression_FXT1")) {
        ran++;
        uint8_t src[8 * 4 * 4], px[8 * 4 * 4];
        for (int i = 0; i < 32; i++) {
            src[4 * i] = 200; src[4 * i + 1] = 100; src[4 * i + 2] = 48; src[4 * i + 3] = 255;
        }
        GLuint t;
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB_FXT1_3DFX, 8, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
        GLint compressed = 0;
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED, &compressed);
        if (glGetError() || !compressed || !draw_texture(t, 8, 4, 0, px)) {
            bad++;
            strcat(why, " fxt1(GL error or not compressed)");
        } else {
            int wrong = 0;
            for (int i = 0; i < 32 && !nogpu; i++)
                wrong += abs(px[4 * i] - 200) > 8 || abs(px[4 * i + 1] - 100) > 8 || abs(px[4 * i + 2] - 48) > 8;
            if (wrong) {
                bad++;
                snprintf(why + strlen(why), sizeof why - strlen(why), " fxt1:%d/32 (first %d %d %d)",
                         wrong, px[0], px[1], px[2]);
            }
        }
        glDeleteTextures(1, &t);
    }
    /* ATC in an ES context */
    EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLContext es = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    eglBindAPI(EGL_OPENGL_API);
    if (es != EGL_NO_CONTEXT && eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, es)) {
        const char *exts = (const char *)glGetString(GL_EXTENSIONS);
        if (exts && strstr(exts, "GL_AMD_compressed_ATC_texture")) {
            ran++;
            /* indices: texel i uses palette entry i & 3 */
            static const uint8_t rgb_mode0[8] = {0x00, 0x7c, 0x1f, 0x00, 0xe4, 0xe4, 0xe4, 0xe4};
            static const uint8_t rgb_mode1[8] = {0x00, 0xc0, 0x00, 0xf8, 0xe4, 0xe4, 0xe4, 0xe4};
            /* palettes from the Compressonator formulas */
            static const uint8_t pal0[4][3] = {{255, 0, 0}, {159, 0, 95}, {95, 0, 159}, {0, 0, 255}};
            static const uint8_t pal1[4][3] = {{0, 0, 0}, {69, 0, 0}, {132, 0, 0}, {255, 0, 0}};
            uint8_t inter[16];  /* alpha 255 / 0, every index 2: (6 * 255 + 0 + 3) / 7 = 219 */
            inter[0] = 255; inter[1] = 0;
            uint64_t idx = 0;
            for (int i = 0; i < 16; i++) idx |= 2ull << (3 * i);
            for (int i = 0; i < 6; i++) inter[2 + i] = idx >> (8 * i);
            memcpy(inter + 8, rgb_mode0, 8);
            struct { const char *name; GLenum fmt; const uint8_t *data; int size; const uint8_t (*pal)[3]; int alpha; } c[] = {
                {"rgb0", 0x8C92 /* GL_ATC_RGB_AMD */, rgb_mode0, 8, pal0, 255},
                {"rgb1", 0x8C92, rgb_mode1, 8, pal1, 255},
                {"interp", 0x87EE /* GL_ATC_RGBA_INTERPOLATED_ALPHA_AMD */, inter, 16, pal0, 219},
            };
            for (int k = 0; k < 3; k++) {
                GLuint t;
                uint8_t px[64];
                glGenTextures(1, &t);
                glBindTexture(GL_TEXTURE_2D, t);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glCompressedTexImage2D(GL_TEXTURE_2D, 0, c[k].fmt, 4, 4, 0, c[k].size, c[k].data);
                if (glGetError() || !draw_texture(t, 4, 4, 1, px)) {
                    bad++;
                    snprintf(why + strlen(why), sizeof why - strlen(why), " atc.%s(GL error)", c[k].name);
                } else {
                    int wrong = 0;
                    for (int i = 0; i < 16 && !nogpu; i++)
                        for (int ch = 0; ch < 4; ch++)
                            wrong += abs(px[4 * i + ch] - (ch < 3 ? c[k].pal[i & 3][ch] : c[k].alpha)) > 1;
                    if (wrong) {
                        bad++;
                        snprintf(why + strlen(why), sizeof why - strlen(why), " atc.%s:%d (texel1 %d %d %d %d)",
                                 c[k].name, wrong, px[4], px[5], px[6], px[7]);
                    }
                }
                glDeleteTextures(1, &t);
            }
        }
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gl);
        eglDestroyContext(dpy, es);
    } else {
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gl);
    }
    if (!ran) {
        printf("SKIP cfmt (no extension)\n");
        return;
    }
    cases++;
    failed += bad != 0;
    printf("CASE cfmt %s (%d formats, %d problems%s)%s\n", bad ? "FAIL" : "pass", ran, bad, why,
           nogpu ? " (built, pixels not checked)" : "");
}

static void tesssbo(int nogpu)
{
    static const char *vs =
        "#version 460\nlayout(std430, binding = 0) buffer C { uint n[4]; uint tcs[2]; float tes[2]; };\n"
        "layout(binding = 0, offset = 0) uniform atomic_uint vc;\n"
        "void main() { const vec2 p[3] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(-1,1));\n"
        "  gl_Position = vec4(p[gl_VertexID % 3], 0.5, 1.0);\n"
        "  atomicAdd(n[0], 1u); atomicCounterIncrement(vc); }\n";
    static const char *tcs =
        "#version 460\nlayout(vertices = 3) out;\n"
        "layout(std430, binding = 0) buffer C { uint n[4]; uint tcs[2]; float tes[2]; };\n"
        "layout(binding = 0, offset = 4) uniform atomic_uint tc;\n"
        "void main() { gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position;\n"
        "  gl_TessLevelOuter[0] = gl_TessLevelOuter[1] = gl_TessLevelOuter[2] = 1.0; gl_TessLevelInner[0] = 1.0;\n"
        "  atomicAdd(n[1], 1u); atomicCounterIncrement(tc);\n"
        "  atomicAdd(tcs[gl_PrimitiveID], uint(gl_InvocationID) + 1u); }\n";
    static const char *tes =
        "#version 460\nlayout(triangles, equal_spacing, ccw) in;\n"
        "layout(std430, binding = 0) buffer C { uint n[4]; uint tcs[2]; float tes[2]; };\n"
        "layout(binding = 0, offset = 8) uniform atomic_uint ec;\n"
        "void main() { vec3 c = gl_TessCoord;\n"
        "  gl_Position = c.x * gl_in[0].gl_Position + c.y * gl_in[1].gl_Position + c.z * gl_in[2].gl_Position;\n"
        "  atomicAdd(n[2], 1u); atomicCounterIncrement(ec);\n"
        "  if (c.x == 1.0) tes[gl_PrimitiveID] = c.x + c.y + c.z + float(gl_PrimitiveID); }\n";
    static const char *fs = "#version 460\nout vec4 o; void main() { o = vec4(0, 1, 0, 1); }\n";
    const char *src[] = {vs, tcs, tes, fs};
    const GLenum type[] = {GL_VERTEX_SHADER, GL_TESS_CONTROL_SHADER, GL_TESS_EVALUATION_SHADER, GL_FRAGMENT_SHADER};
    cases++;
    GLuint p = programn(src, type, 4);
    if (!p) {
        failed++;
        printf("CASE tesssbo FAIL build\n");
        return;
    }
    enum { W = 16 };
    GLuint rb, fbo, vao, buf, abo;
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, W, W);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    glViewport(0, 0, W, W);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    uint32_t zero[8] = {0};
    glGenBuffers(1, &buf);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
    glBufferData(GL_SHADER_STORAGE_BUFFER, sizeof zero, zero, GL_DYNAMIC_READ);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf);
    glGenBuffers(1, &abo);
    glBindBuffer(GL_ATOMIC_COUNTER_BUFFER, abo);
    glBufferData(GL_ATOMIC_COUNTER_BUFFER, 16, zero, GL_DYNAMIC_READ);
    glBindBufferBase(GL_ATOMIC_COUNTER_BUFFER, 0, abo);
    glUseProgram(p);
    glPatchParameteri(GL_PATCH_VERTICES, 3);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawArrays(GL_PATCHES, 0, 6);
    glMemoryBarrier(GL_ALL_BARRIER_BITS);
    int bad = 0;
    char why[300] = "";
    if (glGetError()) { bad++; strcat(why, " GL error"); }
    uint32_t r[8], a[4];
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
    glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof r, r);
    glBindBuffer(GL_ATOMIC_COUNTER_BUFFER, abo);
    glGetBufferSubData(GL_ATOMIC_COUNTER_BUFFER, 0, sizeof a, a);
    uint8_t px[W * W * 4];
    glReadPixels(0, 0, W, W, GL_RGBA, GL_UNSIGNED_BYTE, px);
    float tesv[2];
    memcpy(tesv, &r[6], sizeof tesv);
    if (!nogpu) {
        if (r[1] != 6 || a[1] != 6) bad++;
        if (r[0] < 6 || a[0] != r[0]) bad++;
        if (r[2] < 6 || a[2] != r[2]) bad++;
        if (r[4] != 6 || r[5] != 6) bad++;
        if (tesv[0] != 1.0f || tesv[1] != 2.0f) bad++;
        if (px[1] != 255 || px[0] != 0) bad++;   /* lower-left corner is inside both triangles */
        if (bad)
            snprintf(why, sizeof why, " vs %u/%u tcs %u/%u tes %u/%u ids %u %u tes %g %g px %d %d", r[0], a[0], r[1], a[1],
                     r[2], a[2], r[4], r[5], tesv[0], tesv[1], px[0], px[1]);
    }
    failed += bad != 0;
    printf("CASE tesssbo %s (%d problems%s)%s\n", bad ? "FAIL" : "pass", bad, why,
           nogpu ? " (built and drawn, values not checked)" : "");
    glUseProgram(0);
    glDeleteProgram(p);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteRenderbuffers(1, &rb);
    glDeleteBuffers(1, &buf);
    glDeleteBuffers(1, &abo);
    glDeleteVertexArrays(1, &vao);
}

/* softpipe's linear wrap of one axis (sp_tex_sample.c), then the filter. */
static float wrap_ref(GLenum mode, float s, int off, int n, const float *texel, float border)
{
    float u = s * n + off;
    switch (mode) {
    case GL_CLAMP: u = u < 0 ? 0 : u > n ? n : u; break;
    case GL_MIRROR_CLAMP_EXT: u = fabsf(u); if (u > n) u = n; break;
    case GL_MIRROR_CLAMP_TO_BORDER_EXT: u = fabsf(u); if (u > n + 0.5f) u = n + 0.5f; break;
    default: u = fabsf(u); u = u < 0.5f ? 0.5f : u > n - 0.5f ? n - 0.5f : u; break;
    }
    u -= 0.5f;
    int i0 = (int)floorf(u);
    float w = u - i0;
    float a = i0 < 0 || i0 >= n ? border : texel[i0];
    float b = i0 + 1 < 0 || i0 + 1 >= n ? border : texel[i0 + 1];
    return a + (b - a) * w;
}

static void wrapemu(EGLDisplay dpy, EGLContext gl, int nogpu)
{
    EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6,
                     EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT, EGL_NONE};
    EGLContext cx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    if (cx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, cx)) {
        cases++;
        failed++;
        printf("CASE wrapemu FAIL no 4.6 compatibility context\n");
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gl);
        return;
    }
    if (!has_ext("GL_EXT_texture_mirror_clamp") || !has_ext("GL_ATI_texture_mirror_once")) {
        cases++;
        failed++;
        printf("CASE wrapemu FAIL GL_EXT_texture_mirror_clamp / GL_ATI_texture_mirror_once missing\n");
        goto out;
    }
    {
    enum { NS = 14 };
    static const float sv[NS] = {-1.3f, -0.9f, -0.5f, -0.1f, -0.05f, 0.0f, 0.05f,
                                 0.3f, 0.6f, 0.95f, 1.0f, 1.05f, 1.2f, 1.5f};
    static const GLenum modes[4] = {GL_CLAMP, GL_MIRROR_CLAMP_EXT, GL_MIRROR_CLAMP_TO_BORDER_EXT,
                                    GL_MIRROR_CLAMP_TO_EDGE};
    static const char *mname[4] = {"CLAMP", "MIRROR_CLAMP", "MIRROR_CLAMP_TO_BORDER", "MIRROR_CLAMP_TO_EDGE"};
    static const int offs[3] = {0, -1, 1};
    /* columns 0x20, 0x60, 0xa0, 0xe0 in red; level 1 is the 2x2 average. */
    uint8_t img[4 * 4 * 4];
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            uint8_t *t = img + 4 * (y * 4 + x);
            t[0] = 0x20 + 0x40 * x; t[1] = 0; t[2] = 0; t[3] = 255;
        }
    const float border[4] = {1, 0, 0, 1};
    GLuint tex;
    glGenTextures(1, &tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    float row0[4], row1[2];
    {
        uint8_t l1[2 * 2 * 4];
        glGetTexImage(GL_TEXTURE_2D, 1, GL_RGBA, GL_UNSIGNED_BYTE, l1);
        for (int x = 0; x < 4; x++) row0[x] = img[4 * x] / 255.0f;
        for (int x = 0; x < 2; x++) row1[x] = l1[4 * x] / 255.0f;
    }
    char cs[3][700];
    GLuint p[3];
    int bad = 0, checks = 0;
    char why[1200] = "";
    for (int o = 0; o < 3; o++) {
        snprintf(cs[o], sizeof cs[o],
                 "#version 460 compatibility\nlayout(local_size_x = %d) in;\n"
                 "layout(binding = 0) uniform sampler2D t;\nuniform float lod;\n"
                 "layout(std430, binding = 0) buffer B { float s[%d]; float r[%d]; };\n"
                 "void main() { uint i = gl_LocalInvocationID.x;"
                 " r[i] = textureLodOffset(t, vec2(s[i], 0.5), lod, ivec2(%d, 0)).r; }\n",
                 NS, NS, NS, offs[o]);
        p[o] = compute(cs[o]);
        if (!p[o]) {
            bad++;
            strcat(why, " build");
        }
    }
    GLuint buf;
    glGenBuffers(1, &buf);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
    glBufferData(GL_SHADER_STORAGE_BUFFER, 2 * NS * 4, NULL, GL_DYNAMIC_READ);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf);
    /* lod 0 (min filter LINEAR), 1 and 0.5 (LINEAR_MIPMAP_LINEAR) */
    static const float lods[3] = {0.0f, 1.0f, 0.5f};
    for (int m = 0; m < 4; m++) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, modes[m]);
        for (int l = 0; l < 3; l++) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, l ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
            for (int o = 0; o < 3 && p[o]; o++) {
                float io[2 * NS];
                memcpy(io, sv, sizeof sv);
                for (int k = 0; k < NS; k++) io[NS + k] = -7;
                glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
                glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof io, io);
                glUseProgram(p[o]);
                glUniform1f(glGetUniformLocation(p[o], "lod"), lods[l]);
                glDispatchCompute(1, 1, 1);
                glMemoryBarrier(GL_ALL_BARRIER_BITS);
                glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof io, io);
                if (glGetError()) {
                    bad++;
                    strcat(why, " GLerror");
                }
                for (int k = 0; k < NS && !nogpu; k++) {
                    float w0 = wrap_ref(modes[m], sv[k], offs[o], 4, row0, 1.0f);
                    float w1 = wrap_ref(modes[m], sv[k], offs[o], 2, row1, 1.0f);
                    float want = l == 0 ? w0 : l == 1 ? w1 : 0.5f * (w0 + w1);
                    checks++;
                    if (fabsf(io[NS + k] - want) > 2.5f / 255.0f) {
                        bad++;
                        if (strlen(why) < sizeof why - 80)
                            snprintf(why + strlen(why), sizeof why - strlen(why), " %s lod%g off%d s=%g:%.3f/%.3f",
                                     mname[m], lods[l], offs[o], sv[k], io[NS + k], want);
                    }
                }
            }
        }
    }
    /* Implicit LOD: 28x1 pixels over s = -1.5 .. 1.5 (magnified: level 0). */
    {
        static const char *vs = "#version 460 compatibility\nvoid main() { vec2 c = vec2(gl_VertexID & 1, gl_VertexID >> 1);"
                                " gl_Position = vec4(c * 4.0 - 1.0, 0, 1); }\n";
        static const char *fs = "#version 460 compatibility\nuniform sampler2D t; out vec4 o;\n"
                                "void main() { float s = -1.5 + 3.0 * gl_FragCoord.x / 28.0;"
                                " o = texture(t, vec2(s, 0.5)); }\n";
        GLuint q = program2(vs, fs);
        if (!q) {
            bad++;
            strcat(why, " fs-build");
        }
        GLuint rb, fbo, vao;
        glGenRenderbuffers(1, &rb);
        glBindRenderbuffer(GL_RENDERBUFFER, rb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 28, 1);
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
        glViewport(0, 0, 28, 1);
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        for (int m = 0; m < 4 && q; m++) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, modes[m]);
            glUseProgram(q);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            uint8_t px[28 * 4];
            glReadPixels(0, 0, 28, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
            for (int x = 0; x < 28 && !nogpu; x++) {
                float sx = -1.5f + 3.0f * (x + 0.5f) / 28.0f;
                float want = wrap_ref(modes[m], sx, 0, 4, row0, 1.0f);
                checks++;
                if (fabsf(px[4 * x] / 255.0f - want) > 3.0f / 255.0f) {
                    bad++;
                    if (strlen(why) < sizeof why - 80)
                        snprintf(why + strlen(why), sizeof why - strlen(why), " fs %s s=%.3f:%.3f/%.3f",
                                 mname[m], sx, px[4 * x] / 255.0f, want);
                }
            }
        }
        if (glGetError()) {
            bad++;
            strcat(why, " fs-GLerror");
        }
        glUseProgram(0);
        if (q) glDeleteProgram(q);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &fbo);
        glDeleteRenderbuffers(1, &rb);
        glDeleteVertexArrays(1, &vao);
    }
    for (int o = 0; o < 3; o++)
        if (p[o]) glDeleteProgram(p[o]);
    glDeleteBuffers(1, &buf);
    glDeleteTextures(1, &tex);
    cases++;
    failed += bad != 0;
    printf("CASE wrapemu %s (%d checks, %d problems%s)%s\n", bad ? "FAIL" : "pass", checks, bad, why,
           nogpu ? " (built and drawn, values not checked)" : "");
    }
out:
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gl);
    eglDestroyContext(dpy, cx);
}

#ifndef GL_TEXTURE_ASTC_DECODE_PRECISION_EXT
#define GL_TEXTURE_ASTC_DECODE_PRECISION_EXT 0x8F69
#endif
static void astcdm(EGLDisplay dpy, EGLContext gl, int nogpu)
{
    EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLContext es = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    eglBindAPI(EGL_OPENGL_API);
    cases++;
    if (es == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, es)) {
        failed++;
        printf("CASE astcdm FAIL no ES 3.2 context\n");
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gl);
        return;
    }
    int bad = 0;
    char why[400] = "";
    const char *exts = (const char *)glGetString(GL_EXTENSIONS);
    if (!exts || !strstr(exts, "GL_EXT_texture_compression_astc_decode_mode")) {
        bad++;
        strcat(why, " extension missing");
    } else {
        /* void extent: block mode 0x1fc, LDR, reserved 11, all extents 0x1fff */
        uint8_t blk[16];
        uint64_t lo = 0xfffffffffffffdfcull;
        uint16_t rgba[4] = {0x81f0, 0x0000, 0xffff, 0x4000};
        memcpy(blk, &lo, 8);
        memcpy(blk + 8, rgba, 8);
        static const char *cs =
            "#version 320 es\nlayout(local_size_x = 1) in;\n"
            "layout(binding = 0) uniform highp sampler2D t;\n"
            "layout(std430, binding = 0) buffer B { highp vec4 r; };\n"
            "void main() { r = texelFetch(t, ivec2(1, 2), 0); }\n";
        GLuint p = compute(cs);
        GLuint tex, buf;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glCompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 4, 4, 0, 16, blk);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glGenBuffers(1, &buf);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
        glBufferData(GL_SHADER_STORAGE_BUFFER, 16, NULL, GL_DYNAMIC_READ);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf);
        const float f16[4] = {0x81f0 / 65535.0f, 0, 1, 0x4000 / 65535.0f};
        const float u8[4] = {0x81 / 255.0f, 0, 1, 0x40 / 255.0f};
        for (int mode = 0; mode < 2 && p; mode++) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_ASTC_DECODE_PRECISION_EXT, mode ? GL_RGBA8 : GL_RGBA16F);
            float r[4] = {-1, -1, -1, -1};
            glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, 16, r);
            glUseProgram(p);
            glDispatchCompute(1, 1, 1);
            glMemoryBarrier(GL_ALL_BARRIER_BITS);
            const float *m = glMapBufferRange(GL_SHADER_STORAGE_BUFFER, 0, 16, GL_MAP_READ_BIT);
            if (m) {
                memcpy(r, m, 16);
                glUnmapBuffer(GL_SHADER_STORAGE_BUFFER);
            }
            GLenum e = glGetError();
            int wrong = 0;
            for (int c = 0; c < 4 && !nogpu; c++)
                wrong += fabsf(r[c] - (mode ? u8 : f16)[c]) > (mode ? 0.0002f : 0.0006f);
            if (e || wrong || !m) {
                bad++;
                snprintf(why + strlen(why), sizeof why - strlen(why), " %s:%s%.5f,%.5f,%.5f,%.5f",
                         mode ? "rgba8" : "f16", e ? "GLerror " : "", r[0], r[1], r[2], r[3]);
            }
        }
        if (!p) {
            bad++;
            strcat(why, " build");
        } else
            glDeleteProgram(p);
        glDeleteBuffers(1, &buf);
        glDeleteTextures(1, &tex);
    }
    failed += bad != 0;
    printf("CASE astcdm %s (%d problems%s)%s\n", bad ? "FAIL" : "pass", bad, why,
           nogpu ? " (built, values not checked)" : "");
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gl);
    eglDestroyContext(dpy, es);
}

/* GL bilinear with GL_REPEAT (2D) or GL_CLAMP_TO_EDGE (clamp=1) of one channel */
static float bilin(const float *img, int w, int h, int stride, int ch, float s, float t, int off, int clamp)
{
    float u = s * w - 0.5f + off, v = t * h - 0.5f;
    int i0 = (int)floorf(u), j0 = (int)floorf(v);
    float a = u - i0, bb = v - j0, r = 0;
    for (int k = 0; k < 4; k++) {
        int i = i0 + (k & 1), j = j0 + (k >> 1);
        if (clamp) {
            i = i < 0 ? 0 : i >= w ? w - 1 : i;
            j = j < 0 ? 0 : j >= h ? h - 1 : j;
        } else {
            i = ((i % w) + w) % w;
            j = ((j % h) + h) % h;
        }
        float wt = ((k & 1) ? a : 1 - a) * ((k >> 1) ? bb : 1 - bb);
        r += wt * img[(j * w + i) * stride + ch];
    }
    return r;
}

static void ffilter(EGLDisplay dpy, EGLContext gl, int nogpu)
{
    int bad = 0, checks = 0;
    char why[1000] = "";
    enum { NP = 16 };
    float pts[NP][2];
    for (int k = 0; k < NP; k++) {
        pts[k][0] = -0.3f + 0.17f * k;
        pts[k][1] = 0.9f - 0.13f * k;
    }
    float l0[4 * 4 * 4], l1[2 * 2 * 4], l2[4];
    for (int i = 0; i < 16; i++)
        for (int c = 0; c < 4; c++)
            l0[i * 4 + c] = (float)((i * 7 + c * 5) % 16) * 0.25f - 1.0f;
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < 2; i++)
            for (int c = 0; c < 4; c++)
                l1[(j * 2 + i) * 4 + c] = 3.0f + i - 2.0f * j + c;
    for (int c = 0; c < 4; c++) l2[c] = -5.0f + c;
    GLuint tex;
    glGenTextures(1, &tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexStorage2D(GL_TEXTURE_2D, 3, GL_RGBA32F, 4, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_RGBA, GL_FLOAT, l0);
    glTexSubImage2D(GL_TEXTURE_2D, 1, 0, 0, 2, 2, GL_RGBA, GL_FLOAT, l1);
    glTexSubImage2D(GL_TEXTURE_2D, 2, 0, 0, 1, 1, GL_RGBA, GL_FLOAT, l2);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    char src[2][800];
    GLuint p[2];
    for (int o = 0; o < 2; o++) {
        snprintf(src[o], sizeof src[o],
                 "#version 460\nlayout(local_size_x = %d) in;\n"
                 "layout(binding = 0) uniform sampler2D t;\nuniform float lod;\n"
                 "layout(std430, binding = 0) buffer B { vec2 s[%d]; vec4 r[%d]; };\n"
                 "void main() { uint i = gl_LocalInvocationID.x;"
                 " r[i] = textureLodOffset(t, s[i], lod, ivec2(%d, 0)); }\n", NP, NP, NP, o);
        p[o] = compute(src[o]);
        if (!p[o]) {
            bad++;
            strcat(why, " build");
        }
    }
    GLuint buf;
    glGenBuffers(1, &buf);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
    glBufferData(GL_SHADER_STORAGE_BUFFER, NP * 8 + NP * 16, NULL, GL_DYNAMIC_READ);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf);
    static const float lods[3] = {0.0f, 1.0f, 0.5f};
    for (int l = 0; l < 3; l++)
        for (int o = 0; o < 2 && p[o]; o++) {
            float io[NP * 2 + NP * 4];
            memcpy(io, pts, sizeof pts);
            for (int k = 0; k < NP * 4; k++) io[NP * 2 + k] = -99;
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
            glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof io, io);
            glUseProgram(p[o]);
            glUniform1f(glGetUniformLocation(p[o], "lod"), lods[l]);
            glDispatchCompute(1, 1, 1);
            glMemoryBarrier(GL_ALL_BARRIER_BITS);
            glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof io, io);
            if (glGetError()) {
                bad++;
                strcat(why, " GLerror");
            }
            for (int k = 0; k < NP && !nogpu; k++)
                for (int c = 0; c < 4; c++) {
                    float a = bilin(l0, 4, 4, 4, c, pts[k][0], pts[k][1], o, 0);
                    float b1 = bilin(l1, 2, 2, 4, c, pts[k][0], pts[k][1], o, 0);
                    float want = l == 0 ? a : l == 1 ? b1 : 0.5f * (a + b1);
                    float got = io[NP * 2 + k * 4 + c];
                    checks++;
                    if (fabsf(got - want) > 0.01f) {
                        bad++;
                        if (strlen(why) < sizeof why - 60)
                            snprintf(why + strlen(why), sizeof why - strlen(why), " lod%g off%d p%d.%d:%.3f/%.3f",
                                     lods[l], o, k, c, got, want);
                    }
                }
        }
    for (int o = 0; o < 2; o++)
        if (p[o]) glDeleteProgram(p[o]);
    /* R32F 1D (clamp to edge) and rectangle textures */
    {
        static const float row[4] = {1, 2, 4, 8};
        static const char *cs1 =
            "#version 460\nlayout(local_size_x = 16) in;\n"
            "layout(binding = 0) uniform sampler1D t1;\nlayout(binding = 1) uniform sampler2DRect tr;\n"
            "layout(std430, binding = 0) buffer B { vec2 s[16]; vec4 r[16]; };\n"
            "void main() { uint i = gl_LocalInvocationID.x;"
            " r[i] = vec4(textureLod(t1, s[i].x, 0.0).r, texture(tr, vec2(s[i].x * 4.0, 0.5)).r, 0, 0); }\n";
        GLuint q = compute(cs1), t1, tr;
        glGenTextures(1, &t1);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_1D, t1);
        glTexImage1D(GL_TEXTURE_1D, 0, GL_R32F, 4, 0, GL_RED, GL_FLOAT, row);
        glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glGenTextures(1, &tr);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_RECTANGLE, tr);
        glTexImage2D(GL_TEXTURE_RECTANGLE, 0, GL_R32F, 4, 1, 0, GL_RED, GL_FLOAT, row);
        glTexParameteri(GL_TEXTURE_RECTANGLE, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_RECTANGLE, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glActiveTexture(GL_TEXTURE0);
        if (!q) {
            bad++;
            strcat(why, " 1d-build");
        } else {
            float io[NP * 2 + NP * 4];
            memcpy(io, pts, sizeof pts);
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
            glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof io, io);
            glUseProgram(q);
            glDispatchCompute(1, 1, 1);
            glMemoryBarrier(GL_ALL_BARRIER_BITS);
            glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof io, io);
            for (int k = 0; k < NP && !nogpu; k++) {
                float want = bilin(row, 4, 1, 1, 0, pts[k][0], 0.5f, 0, 1);
                checks += 2;
                for (int c = 0; c < 2; c++)
                    if (fabsf(io[NP * 2 + k * 4 + c] - want) > 0.01f) {
                        bad++;
                        if (strlen(why) < sizeof why - 60)
                            snprintf(why + strlen(why), sizeof why - strlen(why), " %s p%d:%.3f/%.3f",
                                     c ? "rect" : "1d", k, io[NP * 2 + k * 4 + c], want);
                    }
            }
            glDeleteProgram(q);
        }
        glDeleteTextures(1, &t1);
        glDeleteTextures(1, &tr);
    }
    /* RGBA32F cube map: +X face texels i + 2j (2x2), others 9; directions to s,t = (0.5, 0.5)
     * and (0.375, 0.5) on +X: 1.5 and 1.25. */
    {
        static const char *csc =
            "#version 460\nlayout(local_size_x = 2) in;\n"
            "layout(binding = 0) uniform samplerCube tc;\n"
            "layout(std430, binding = 0) buffer B { vec2 s[16]; vec4 r[16]; };\n"
            "const vec3 d[2] = vec3[2](vec3(1, 0, 0), vec3(1, 0, 0.25));\n"
            "void main() { uint i = gl_LocalInvocationID.x; r[i] = textureLod(tc, d[i], 0.0); }\n";
        GLuint q = compute(csc), tcube;
        glGenTextures(1, &tcube);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_CUBE_MAP, tcube);
        for (int fc = 0; fc < 6; fc++) {
            float px[2 * 2 * 4];
            for (int t = 0; t < 4; t++)
                for (int c = 0; c < 4; c++) px[t * 4 + c] = fc == 0 ? (float)((t & 1) + 2 * (t >> 1)) : 9.0f;
            glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + fc, 0, GL_RGBA32F, 2, 2, 0, GL_RGBA, GL_FLOAT, px);
        }
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        if (!q) {
            bad++;
            strcat(why, " cube-build");
        } else {
            float io[NP * 2 + NP * 4];
            memset(io, 0, sizeof io);
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
            glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof io, io);
            glUseProgram(q);
            glDispatchCompute(1, 1, 1);
            glMemoryBarrier(GL_ALL_BARRIER_BITS);
            glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof io, io);
            const float want[2] = {1.5f, 1.25f};
            for (int k = 0; k < 2 && !nogpu; k++) {
                checks++;
                if (fabsf(io[NP * 2 + k * 4] - want[k]) > 0.01f) {
                    bad++;
                    snprintf(why + strlen(why), sizeof why - strlen(why), " cube%d:%.3f/%.3f", k,
                             io[NP * 2 + k * 4], want[k]);
                }
            }
            glDeleteProgram(q);
        }
        glDeleteTextures(1, &tcube);
    }
    glDeleteBuffers(1, &buf);
    glDeleteTextures(1, &tex);
    /* ES 3.2 reports the extension */
    {
        EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
        eglBindAPI(EGL_OPENGL_ES_API);
        EGLContext es = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
        eglBindAPI(EGL_OPENGL_API);
        if (es != EGL_NO_CONTEXT && eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, es)) {
            const char *e = (const char *)glGetString(GL_EXTENSIONS);
            if (!e || !strstr(e, "GL_OES_texture_float_linear")) {
                bad++;
                strcat(why, " ES:no-OES_texture_float_linear");
            }
            eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gl);
            eglDestroyContext(dpy, es);
        } else {
            bad++;
            strcat(why, " ES:no-context");
        }
    }
    cases++;
    failed += bad != 0;
    printf("CASE ffilter %s (%d checks, %d problems%s)%s\n", bad ? "FAIL" : "pass", checks, bad, why,
           nogpu ? " (built, values not checked)" : "");
}

#ifndef GL_TEXTURE_REDUCTION_MODE_ARB
#define GL_TEXTURE_REDUCTION_MODE_ARB 0x9366
#define GL_WEIGHTED_AVERAGE_ARB 0x9367
#endif
static float reduce_ref(const uint8_t *img, int w, int h, int ch, float s, float t, int max)
{
    float u = s * w - 0.5f, v = t * h - 0.5f;
    int i0 = (int)floorf(u), j0 = (int)floorf(v);
    float a = u - i0, bb = v - j0, r = max ? -1 : 2;
    for (int k = 0; k < 4; k++) {
        if (((k & 1) && a == 0) || ((k >> 1) && bb == 0))
            continue;
        int i = (((i0 + (k & 1)) % w) + w) % w, j = (((j0 + (k >> 1)) % h) + h) % h;
        float x = img[(j * w + i) * 4 + ch] / 255.0f;
        r = max ? fmaxf(r, x) : fminf(r, x);
    }
    return r;
}

static void minmax(int nogpu)
{
    int bad = 0, checks = 0;
    char why[800] = "";
    if (!has_ext("GL_ARB_texture_filter_minmax")) {
        cases++;
        failed++;
        printf("CASE minmax FAIL GL_ARB_texture_filter_minmax missing\n");
        return;
    }
    enum { NP = 16 };
    float pts[NP][2];
    for (int k = 0; k < NP; k++) {
        pts[k][0] = k < 4 ? (k + 0.5f) / 4.0f : -0.2f + 0.11f * k;
        pts[k][1] = k < 4 ? 0.375f : 0.85f - 0.07f * k;
    }
    uint8_t img[4 * 4 * 4];
    for (int i = 0; i < 64; i++) img[i] = (uint8_t)((i * 53 + 17) & 0xff);
    GLuint tex;
    glGenTextures(1, &tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    static const char *cs =
        "#version 460\nlayout(local_size_x = 16) in;\n"
        "layout(binding = 0) uniform sampler2D t;\n"
        "layout(std430, binding = 0) buffer B { vec2 s[16]; vec4 r[16]; };\n"
        "void main() { uint i = gl_LocalInvocationID.x; r[i] = textureLod(t, s[i], 0.0); }\n";
    GLuint p = compute(cs), buf;
    if (!p) {
        bad++;
        strcat(why, " build");
    }
    glGenBuffers(1, &buf);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
    glBufferData(GL_SHADER_STORAGE_BUFFER, NP * 24, NULL, GL_DYNAMIC_READ);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf);
    for (int mx = 0; mx < 2 && p; mx++) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_REDUCTION_MODE_ARB, mx ? GL_MAX : GL_MIN);
        float io[NP * 6];
        memcpy(io, pts, sizeof pts);
        for (int k = 0; k < NP * 4; k++) io[NP * 2 + k] = -9;
        glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof io, io);
        glUseProgram(p);
        glDispatchCompute(1, 1, 1);
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
        glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof io, io);
        if (glGetError()) {
            bad++;
            strcat(why, " GLerror");
        }
        for (int k = 0; k < NP && !nogpu; k++)
            for (int c = 0; c < 4; c++) {
                float want = reduce_ref(img, 4, 4, c, pts[k][0], pts[k][1], mx);
                float got = io[NP * 2 + k * 4 + c];
                checks++;
                if (fabsf(got - want) > 1.5f / 255.0f) {
                    bad++;
                    if (strlen(why) < sizeof why - 60)
                        snprintf(why + strlen(why), sizeof why - strlen(why), " %s p%d.%d:%.3f/%.3f",
                                 mx ? "max" : "min", k, c, got, want);
                }
            }
    }
    if (p) glDeleteProgram(p);
    glDeleteBuffers(1, &buf);
    glDeleteTextures(1, &tex);
    cases++;
    failed += bad != 0;
    printf("CASE minmax %s (%d checks, %d problems%s)%s\n", bad ? "FAIL" : "pass", checks, bad, why,
           nogpu ? " (built, values not checked)" : "");
}

static void snormrt(EGLDisplay dpy, EGLContext gl, int nogpu)
{
    EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLContext es = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    eglBindAPI(EGL_OPENGL_API);
    cases++;
    if (es == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, es)) {
        failed++;
        printf("CASE snormrt FAIL no ES 3.2 context\n");
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gl);
        return;
    }
    int bad = 0;
    char why[600] = "";
    const char *exts = (const char *)glGetString(GL_EXTENSIONS);
    if (!exts || !strstr(exts, "GL_EXT_render_snorm")) {
        bad++;
        strcat(why, " extension missing");
    } else {
        static const char *vs = "#version 320 es\nvoid main() { vec2 c = vec2(gl_VertexID & 1, gl_VertexID >> 1);"
                                " gl_Position = vec4(c * 4.0 - 1.0, 0, 1); }\n";
        static const char *fs = "#version 320 es\nprecision highp float; out vec4 o;"
                                " void main() { o = vec4(0.75, -0.75, 0.5, -2.0); }\n";
        GLuint p = program2(vs, fs), vao;
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        struct { const char *name; GLenum ifmt, fmt; int n; } f[3] = {
            {"RGBA8", GL_RGBA8_SNORM, GL_RGBA, 4}, {"RG8", GL_RG8_SNORM, GL_RG, 2}, {"R8", GL_R8_SNORM, GL_RED, 1}};
        const float cleared[4] = {-0.5f, 0.25f, -1.0f, 1.0f};
        const float blended[4] = {0.25f, -0.5f, -0.5f, 0.0f};
        for (int k = 0; k < 3 && p; k++) {
            GLuint tex, fbo;
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexStorage2D(GL_TEXTURE_2D, 1, f[k].ifmt, 8, 8);
            glGenFramebuffers(1, &fbo);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
            GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            if (st != GL_FRAMEBUFFER_COMPLETE) {
                bad++;
                snprintf(why + strlen(why), sizeof why - strlen(why), " %s:incomplete(0x%x)", f[k].name, st);
                goto next;
            }
            glViewport(0, 0, 8, 8);
            for (int pass = 0; pass < 2; pass++) {
                if (pass == 0) {
                    glDisable(GL_BLEND);
                    glClearColor(cleared[0], cleared[1], cleared[2], cleared[3]);
                    glClear(GL_COLOR_BUFFER_BIT);
                } else {
                    glEnable(GL_BLEND);
                    glBlendFunc(GL_ONE, GL_ONE);
                    glUseProgram(p);
                    glDrawArrays(GL_TRIANGLES, 0, 3);
                    glDisable(GL_BLEND);
                }
                int8_t px[8 * 8 * 4];
                memset(px, 0x55, sizeof px);
                glReadPixels(0, 0, 8, 8, GL_RGBA, GL_BYTE, px);
                GLenum e = glGetError();
                int wrong = 0;
                for (int c = 0; c < 4 && !nogpu; c++) {
                    float want = c < f[k].n ? (pass ? blended : cleared)[c] : (c == 3 ? 1.0f : 0.0f);
                    float got = px[(4 * 8 + 4) * 4 + c] < -127 ? -1.0f : px[(4 * 8 + 4) * 4 + c] / 127.0f;
                    wrong += fabsf(got - want) > 1.5f / 127.0f;
                }
                if (e || wrong) {
                    bad++;
                    snprintf(why + strlen(why), sizeof why - strlen(why), " %s:%s%s%d,%d,%d,%d", f[k].name,
                             pass ? "blend " : "clear ", e ? "GLerror " : "",
                             px[(4 * 8 + 4) * 4], px[(4 * 8 + 4) * 4 + 1], px[(4 * 8 + 4) * 4 + 2],
                             px[(4 * 8 + 4) * 4 + 3]);
                }
            }
        next:
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glDeleteFramebuffers(1, &fbo);
            glDeleteTextures(1, &tex);
        }
        if (!p) {
            bad++;
            strcat(why, " build");
        } else
            glDeleteProgram(p);
        glDeleteVertexArrays(1, &vao);
    }
    failed += bad != 0;
    printf("CASE snormrt %s (%d problems%s)%s\n", bad ? "FAIL" : "pass", bad, why,
           nogpu ? " (built and drawn, pixels not checked)" : "");
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gl);
    eglDestroyContext(dpy, es);
}

static void tbo(EGLDisplay dpy, EGLContext gl, int nogpu)
{
    EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6,
                     EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT, EGL_NONE};
    EGLContext cx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    if (cx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, cx)) {
        cases++;
        failed++;
        printf("CASE tbo FAIL no 4.6 compatibility context\n");
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gl);
        return;
    }
    if (!has_ext("GL_ARB_texture_buffer_object")) {
        printf("SKIP tbo (no extension)\n");
        goto out;
    }
    {
    /* texel bytes: 0x40, 0x80, 0xc0, 0xff (8-bit); halves 0.25, 0.5; floats 0.75 */
    static const uint8_t b8[4] = {0x40, 0x80, 0xc0, 0xff};
    static const uint16_t h16[2] = {0x3400, 0x3800};
    static const float f32[1] = {0.75f};
    const float u0 = 0x40 / 255.0f, u1 = 0x80 / 255.0f, u2 = 0xc0 / 255.0f;
    struct { const char *name; GLenum fmt; const void *data; int size; float want[4]; } c[] = {
        {"A8", GL_ALPHA8, b8, 1, {0, 0, 0, u0}},
        {"L8", GL_LUMINANCE8, b8, 1, {u0, u0, u0, 1}},
        {"LA8", GL_LUMINANCE8_ALPHA8, b8, 2, {u0, u0, u0, u1}},
        {"I8", GL_INTENSITY8, b8, 1, {u0, u0, u0, u0}},
        {"R8", GL_R8, b8, 1, {u0, 0, 0, 1}},
        {"RG8", GL_RG8, b8, 2, {u0, u1, 0, 1}},
        {"RGBA8", GL_RGBA8, b8, 4, {u0, u1, u2, 1}},
        {"A16F", GL_ALPHA16F_ARB, h16, 2, {0, 0, 0, 0.25f}},
        {"LA16F", GL_LUMINANCE_ALPHA16F_ARB, h16, 4, {0.25f, 0.25f, 0.25f, 0.5f}},
        {"L32F", GL_LUMINANCE32F_ARB, f32, 4, {0.75f, 0.75f, 0.75f, 1}},
        {"I32F", GL_INTENSITY32F_ARB, f32, 4, {0.75f, 0.75f, 0.75f, 0.75f}},
    };
    static const char *cs =
        "#version 460 compatibility\nlayout(local_size_x = 1) in;\n"
        "layout(binding = 0) uniform samplerBuffer t;\n"
        "layout(std430, binding = 0) buffer B { vec4 r; };\n"
        "void main() { r = texelFetch(t, 0); }\n";
    GLuint p = compute(cs);
    int bad = 0, n = sizeof c / sizeof c[0];
    char why[400] = "";
    if (!p) {
        bad++;
        strcat(why, " build");
    }
    GLuint out;
    glGenBuffers(1, &out);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, out);
    glBufferData(GL_SHADER_STORAGE_BUFFER, 16, NULL, GL_DYNAMIC_READ);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, out);
    for (int k = 0; k < n && p; k++) {
        GLuint buf, tex;
        glGenBuffers(1, &buf);
        glBindBuffer(GL_TEXTURE_BUFFER, buf);
        glBufferData(GL_TEXTURE_BUFFER, 16, NULL, GL_STATIC_DRAW);
        glBufferSubData(GL_TEXTURE_BUFFER, 0, c[k].size, c[k].data);
        glGenTextures(1, &tex);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_BUFFER, tex);
        glTexBuffer(GL_TEXTURE_BUFFER, c[k].fmt, buf);
        float r[4] = {-1, -1, -1, -1};
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, out);
        glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, 16, r);
        glUseProgram(p);
        glDispatchCompute(1, 1, 1);
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
        glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, 16, r);
        GLenum e = glGetError();
        int wrong = 0;
        for (int ch = 0; ch < 4 && !nogpu; ch++)
            wrong += fabsf(r[ch] - c[k].want[ch]) > 0.002f;
        if (e || wrong) {
            bad++;
            snprintf(why + strlen(why), sizeof why - strlen(why), " %s:%s%g,%g,%g,%g", c[k].name,
                     e ? "GLerror " : "", r[0], r[1], r[2], r[3]);
        }
        glDeleteTextures(1, &tex);
        glDeleteBuffers(1, &buf);
    }
    glDeleteBuffers(1, &out);
    if (p) glDeleteProgram(p);
    cases++;
    failed += bad != 0;
    printf("CASE tbo %s (%d formats, %d problems%s)%s\n", bad ? "FAIL" : "pass", n, bad, why,
           nogpu ? " (built, values not checked)" : "");
    }
out:
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gl);
    eglDestroyContext(dpy, cx);
}

static void msrtt(EGLDisplay dpy, EGLContext gl, int nogpu)
{
    EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLContext es = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    eglBindAPI(EGL_OPENGL_API);
    cases++;
    if (es == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, es)) {
        failed++;
        printf("CASE msrtt FAIL no ES 3.2 context\n");
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gl);
        return;
    }
    const char *exts = (const char *)glGetString(GL_EXTENSIONS);
    if (!exts || !strstr(exts, "GL_EXT_multisampled_render_to_texture")) {
        cases--;
        printf("SKIP msrtt (no extension)\n");
        goto out;
    }
    {
    /* from GLES2/gl2ext.h, which does not mix with the desktop headers */
    typedef void (*fbms_proc)(GLenum, GLenum, GLenum, GLuint, GLint, GLsizei);
    fbms_proc fbms = (fbms_proc)eglGetProcAddress("glFramebufferTexture2DMultisampleEXT");
    static const char *vs = "#version 320 es\nlayout(location = 0) in vec2 p; void main() { gl_Position = vec4(p, 0, 1); }\n";
    static const char *fs = "#version 320 es\nprecision mediump float; uniform vec4 col; out vec4 c; void main() { c = col; }\n";
    GLuint p = program2(vs, fs);
    if (!p) {
        failed++;
        printf("CASE msrtt FAIL build\n");
        goto out;
    }
    enum { W = 16 };
    GLuint tex, fbo, vbo, vao;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, W);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    fbms(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0, 4);
    GLint samples = 0;
    glGetIntegerv(GL_SAMPLES, &samples);
    int bad = 0;
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE || samples != 4) {
        bad++;
        printf("  framebuffer incomplete or GL_SAMPLES %d\n", samples);
    }
    /* pass 1: blue, then a green triangle below the diagonal x = y */
    /* pass 2: a red triangle above the anti-diagonal x + y = 0, drawn after a finish */
    static const float tri[2][6] = {{-1, -1, 1, -1, 1, 1}, {-1, -1, -1, 1, 1, -1}};
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof tri, tri, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glUseProgram(p);
    GLint col = glGetUniformLocation(p, "col");
    glViewport(0, 0, W, W);
    glClearColor(0, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glUniform4f(col, 0, 1, 0, 1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void *)0);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glFinish();
    uint8_t px1[W][W][4], px2[W][W][4];
    glReadPixels(0, 0, W, W, GL_RGBA, GL_UNSIGNED_BYTE, px1);
    glUniform4f(col, 1, 0, 0, 1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void *)(6 * sizeof(float)));
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glReadPixels(0, 0, W, W, GL_RGBA, GL_UNSIGNED_BYTE, px2);
    if (nogpu) {
        printf("CASE msrtt pass (built and drawn, pixels not checked)\n");
        goto done;
    }
    {
    int blended1 = 0, blended2 = 0;
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++) {
            const uint8_t *a = px1[y][x], *b = px2[y][x];
            /* every pixel stays opaque: the samples never mix with a cleared 0 */
            if ((a[3] != 255 || b[3] != 255) && bad++ < 6)
                printf("  pixel %d,%d alpha %u then %u\n", x, y, a[3], b[3]);
            if (x == y)        /* on the pass-1 edge: green and blue, resolved */
                blended1 += a[1] > 20 && a[1] < 235 && a[2] > 20 && a[2] < 235 && a[0] == 0;
            if (x + y == W - 1) /* on the pass-2 edge: red and what pass 1 left */
                blended2 += b[0] > 20 && b[0] < 235 && (b[1] > 20 || b[2] > 20);
            /* far from pass 2's triangle, pass 1's resolved value must survive the load */
            if (x + y > W + 2 && memcmp(a, b, 4) && bad++ < 6)
                printf("  pixel %d,%d changed %u,%u,%u -> %u,%u,%u\n", x, y, a[0], a[1], a[2], b[0], b[1], b[2]);
        }
    if (blended1 < W / 2 || blended2 < W / 2) {
        bad++;
        printf("  resolved edge pixels: pass 1 %d, pass 2 %d of %d\n", blended1, blended2, W);
    }
    if (glGetError() != GL_NO_ERROR) {
        bad++;
        printf("  GL error\n");
    }
    failed += bad != 0;
    printf("CASE msrtt %s (%d problems)\n", bad ? "FAIL" : "pass", bad);
    }
done:
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
    glDeleteBuffers(1, &vbo);
    glDeleteVertexArrays(1, &vao);
    glDeleteProgram(p);
    }
out:
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gl);
    eglDestroyContext(dpy, es);
}

static GLuint fg_tex(GLenum ifmt, GLenum fmt, GLenum type, int w, int h)
{
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, ifmt, w, h, 0, fmt, type, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

static void samp32(int nogpu)
{
    static const GLenum q[] = {GL_MAX_TEXTURE_IMAGE_UNITS, GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS,
                               GL_MAX_GEOMETRY_TEXTURE_IMAGE_UNITS, GL_MAX_COMPUTE_TEXTURE_IMAGE_UNITS,
                               GL_MAX_TESS_EVALUATION_TEXTURE_IMAGE_UNITS};
    static const char *qn[] = {"fs", "vs", "gs", "cs", "tes"};
    int bad = 0;
    for (int i = 0; i < 5; i++) {
        GLint v = 0;
        glGetIntegerv(q[i], &v);
        if (v < 32) {
            printf("  samp32 %s units %d (want 32)\n", qn[i], v);
            bad++;
        }
    }
    static const char *vs = "#version 460\nvoid main(){vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1)*4.0-1.0;gl_Position=vec4(p,0,1);}\n";
    static const char *fs = "#version 460\nuniform usampler2D t[32];\nlayout(location=0) out uvec4 o;\n"
                            "void main(){uint s=0u;for(int i=0;i<32;i++)s|=texelFetch(t[i],ivec2(0),0).r;o=uvec4(s);}\n";
    GLuint p = program2(vs, fs);
    if (!p) {
        printf("  samp32 program did not build\n");
        bad++;
    } else {
        GLuint tex[32], rt, fbo, vao;
        glGenTextures(32, tex);
        glUseProgram(p);
        for (int i = 0; i < 32; i++) {
            GLuint v = 1u << i;
            glActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(GL_TEXTURE_2D, tex[i]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R32UI, 1, 1, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, &v);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            char n[16];
            snprintf(n, sizeof n, "t[%d]", i);
            glUniform1i(glGetUniformLocation(p, n), i);
        }
        glActiveTexture(GL_TEXTURE0);
        glGenTextures(1, &rt);
        glBindTexture(GL_TEXTURE_2D, rt);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_R32UI, 4, 4);
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt, 0);
        glViewport(0, 0, 4, 4);
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        GLuint px[16] = {0};
        glReadPixels(0, 0, 4, 4, GL_RED_INTEGER, GL_UNSIGNED_INT, px);
        GLenum err = glGetError();
        if (err) {
            printf("  samp32 GL error 0x%x\n", err);
            bad++;
        } else if (!nogpu) {
            int wrong = 0;
            for (int i = 0; i < 16; i++)
                wrong += px[i] != 0xffffffffu;
            if (wrong) {
                printf("  samp32 %d of 16 pixels wrong (first 0x%08x)\n", wrong, px[0]);
                bad++;
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &rt);
        glDeleteTextures(32, tex);
        glDeleteVertexArrays(1, &vao);
        glDeleteProgram(p);
    }
    cases++;
    if (bad)
        failed++;
    printf("CASE samp32 %s%s\n", bad ? "FAIL" : "pass", nogpu ? " (built and drawn, pixels not checked)" : "");
}

static void so_segv(int sig)
{
    void *f[48];
    int n = backtrace(f, 48);
    backtrace_symbols_fd(f, n, 2);
    _exit(128 + sig);
}

static void fbogodot(int nogpu)
{
    (void)nogpu;
    static const struct { const char *n; GLenum ifmt, fmt, type; } col[] = {
        {"none", 0, 0, 0},
        {"rgba8", GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE},
        {"rgb10a2", GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV},
        {"rgba16f", GL_RGBA16F, GL_RGBA, GL_FLOAT},
        {"r11g11b10f", GL_R11F_G11F_B10F, GL_RGB, GL_UNSIGNED_INT_10F_11F_11F_REV},
        {"rgba16f_half", GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT},
    };
    enum { D_NONE, D_TEX_DS, D_TEX_D24, D_TEX_D32F, D_RB_DS, D_COUNT };
    static const char *dn[D_COUNT] = {"none", "tex_d24s8@DS", "tex_d24@D", "tex_d32f@D", "rb_d24s8@DS"};
    int bad = 0, n = 0;
    /* Godot's own internal size; this many textures also reaches util_throttle_memory_usage,
     * whose fence wait crashed before 0080 when no sync file could be exported (the shim). */
    const int small = getenv("FBOGODOT_SMALL") != NULL; /* stays under the throttle */
    const int w = small ? 261 : 1043, h = small ? 135 : 540;
    const int trace = getenv("FBOGODOT_TRACE") != NULL;
    if (trace)
        signal(SIGSEGV, so_segv);
    while (glGetError() != GL_NO_ERROR) {}
    for (unsigned c = 0; c < sizeof(col) / sizeof(col[0]); c++)
        for (int d = 0; d < D_COUNT; d++) {
            if (c == 0 && d == D_NONE)
                continue;
            GLuint fbo, ct = 0, dt = 0, rb = 0;
            if (trace)
                fprintf(stderr, "  fbogodot try %s + %s\n", col[c].n, dn[d]);
            glGenFramebuffers(1, &fbo);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            if (col[c].ifmt) {
                ct = fg_tex(col[c].ifmt, col[c].fmt, col[c].type, w, h);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ct, 0);
            } else {
                glDrawBuffer(GL_NONE);
                glReadBuffer(GL_NONE);
            }
            switch (d) {
            case D_TEX_DS:
                dt = fg_tex(GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, w, h);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, dt, 0);
                break;
            case D_TEX_D24:
                dt = fg_tex(GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, w, h);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, dt, 0);
                break;
            case D_TEX_D32F:
                dt = fg_tex(GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, w, h);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, dt, 0);
                break;
            case D_RB_DS:
                glGenRenderbuffers(1, &rb);
                glBindRenderbuffer(GL_RENDERBUFFER, rb);
                glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb);
                break;
            }
            GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            GLenum err = glGetError();
            n++;
            if (st != GL_FRAMEBUFFER_COMPLETE || err) {
                bad++;
                printf("  fbogodot %s + %s: status 0x%x (%u) error 0x%x\n", col[c].n, dn[d], st, st, err);
            }
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glDeleteFramebuffers(1, &fbo);
            glDeleteTextures(1, &ct);
            glDeleteTextures(1, &dt);
            glDeleteRenderbuffers(1, &rb);
        }
    /* MSAA: Godot's 3D msaa buffers are 4x renderbuffers (colour + D24S8) or 2D multisample textures. */
    for (unsigned c = 1; c < 5; c++)
        for (int tex = 0; tex < 2; tex++) {
            GLuint fbo, o[2];
            if (trace)
                fprintf(stderr, "  fbogodot try msaa4 %s %s\n", tex ? "tex" : "rb", col[c].n);
            glGenFramebuffers(1, &fbo);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            if (tex) {
                glGenTextures(2, o);
                glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, o[0]);
                glTexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, 4, col[c].ifmt, w, h, GL_TRUE);
                glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, o[1]);
                glTexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, 4, GL_DEPTH24_STENCIL8, w, h, GL_TRUE);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D_MULTISAMPLE, o[0], 0);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D_MULTISAMPLE, o[1], 0);
            } else {
                glGenRenderbuffers(2, o);
                glBindRenderbuffer(GL_RENDERBUFFER, o[0]);
                glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, col[c].ifmt, w, h);
                glBindRenderbuffer(GL_RENDERBUFFER, o[1]);
                glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_DEPTH24_STENCIL8, w, h);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, o[0]);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, o[1]);
            }
            GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            GLenum err = glGetError();
            n++;
            if (st != GL_FRAMEBUFFER_COMPLETE || err) {
                bad++;
                printf("  fbogodot msaa4 %s %s + d24s8: status 0x%x (%u) error 0x%x\n", tex ? "tex" : "rb",
                       col[c].n, st, st, err);
            }
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glDeleteFramebuffers(1, &fbo);
            if (tex)
                glDeleteTextures(2, o);
            else
                glDeleteRenderbuffers(2, o);
        }
    cases++;
    if (bad)
        failed++;
    printf("CASE fbogodot %s (%d of %d incomplete)\n", bad ? "FAIL" : "pass", bad, n);
}

int main(int argc, char **argv)
{
    PFNEGLGETPLATFORMDISPLAYEXTPROC gpd =
        (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    if (!eglInitialize(dpy, NULL, NULL))
        return 2;
    eglBindAPI(EGL_OPENGL_API);
    EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6,
                     EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    if (ctx == EGL_NO_CONTEXT) {
        /* Older kits (Pi5-next alone: GL 4.0): 3.3 core, the version Godot asks for, so the
         * desktop-only cases (fbogodot) still run; 4.6 cases fail on their own checks. */
        attr[1] = 3;
        attr[3] = 3;
        ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    }
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx))
        return 2;
    printf("CONTEXT %s | %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
    const char *want = argc > 1 ? argv[1] : "all";
    int nogpu = getenv("PROBE_NOGPU") != NULL;
    if (!strcmp(want, "all") || strstr(want, "intfn2"))
        intfn2(nogpu);
    if (!strcmp(want, "all") || strstr(want, "fatomic"))
        fatomic(nogpu);
    if (!strcmp(want, "all") || strstr(want, "mview"))
        mview(nogpu);
    if (!strcmp(want, "all") || strstr(want, "ballot"))
        ballot(nogpu);
    if (!strcmp(want, "all") || strstr(want, "septf"))
        septf(nogpu);
    if (!strcmp(want, "all") || strstr(want, "tfgap"))
        tfgap(nogpu);
    if (!strcmp(want, "all") || strstr(want, "fbogodot"))
        fbogodot(nogpu);
    if (!strcmp(want, "all") || strstr(want, "samp32"))
        samp32(nogpu);
    if (!strcmp(want, "all") || strstr(want, "vpswz"))
        vpswz(nogpu);
    if (!strcmp(want, "all") || strstr(want, "teslayer"))
        teslayer(nogpu);
    if (!strcmp(want, "all") || strstr(want, "csderiv"))
        csderiv(nogpu);
    if (!strcmp(want, "all") || strstr(want, "tesssbo"))
        tesssbo(nogpu);
    if (!strcmp(want, "all") || strstr(want, "half"))
        half(nogpu);
    if (!strcmp(want, "all") || strstr(want, "msrtt"))
        msrtt(dpy, ctx, nogpu);
    if (!strcmp(want, "all") || strstr(want, "tbo"))
        tbo(dpy, ctx, nogpu);
    if (!strcmp(want, "all") || strstr(want, "cfmt"))
        cfmt(dpy, ctx, nogpu);
    if (!strcmp(want, "all") || strstr(want, "wrapemu"))
        wrapemu(dpy, ctx, nogpu);
    if (!strcmp(want, "all") || strstr(want, "astcdm"))
        astcdm(dpy, ctx, nogpu);
    if (!strcmp(want, "all") || strstr(want, "ffilter"))
        ffilter(dpy, ctx, nogpu);
    if (!strcmp(want, "all") || strstr(want, "minmax"))
        minmax(nogpu);
    if (!strcmp(want, "all") || strstr(want, "snormrt"))
        snormrt(dpy, ctx, nogpu);
    printf("END cases=%d failed=%d\n", cases, failed);
    return failed != 0;
}

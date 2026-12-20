#version 450
// NVIDIA Image Scaling (NIS) scaler + sharpen as one fragment pass (or an 8 x 8 compute pass
// without shared memory), for upchain. A port of NVScaler() in nis/NIS_Scaler.h (NVIDIA Image
// Scaling SDK v1.0.3):
//   Copyright(c) 2022 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
//   MIT licence, full text in nis/LICENSE.txt.
// The official scaler is a compute shader: a thread group fills a luma tile and an edge map in
// shared memory, then every thread filters from them. Here every output pixel reads its own 6 x 6
// luma neighbourhood and works out its own four edge-map values; the filters (GetEdgeMap, CalcLTI,
// EvalPoly6, FilterNormal, AddDirFilters, the chroma correction) are the official code with the
// shared arrays replaced by values read from the same coefficient textures. SDR mode only
// (NIS_HDR_MODE_NONE), no viewport support, no NV12, output not clamped: as the VK sample.
//   -DFRAGMENT (else compute, 8 x 8)   -DNIS_FRAG_GATHER: the luma tile by textureGather (27) not
//   texelFetch (36), as NIS_TEXTURE_GATHER does for the official tile.
// Bindings: 0 input (linear, clamp), 1 coef_scaler, 2 coef_usm (rgba16f 2 x 64, nearest),
// compute: 3 the output image. Push constants: nis_push.glsl.
#extension GL_GOOGLE_include_directive : require
#include "nis_push.glsl"

layout(binding = 0) uniform sampler2D in_texture;
layout(binding = 1) uniform sampler2D coef_scaler;
layout(binding = 2) uniform sampler2D coef_usm;
#ifdef FRAGMENT
layout(location = 0) in vec2 uv_in;
layout(location = 0) out vec4 shown;
#else
layout(local_size_x = 8, local_size_y = 8) in;
layout(binding = 3, rgba8) uniform writeonly image2D out_texture;
#endif

#define kPhaseCount 64
#define saturate(x) clamp(x, 0.0, 1.0)

float getY(vec3 rgba) { return 0.2126 * rgba.x + 0.7152 * rgba.y + 0.0722 * rgba.z; }

// GetEdgeMap(p, i, j) of NIS_Scaler.h on the 3 x 3 luma at q[i..i+2][j..j+2] of a 4 x 4 block.
vec4 GetEdgeMap(float p[4][4], int i, int j)
{
    const float g_0 = abs(p[0 + i][0 + j] + p[0 + i][1 + j] + p[0 + i][2 + j] - p[2 + i][0 + j] - p[2 + i][1 + j] - p[2 + i][2 + j]);
    const float g_45 = abs(p[1 + i][0 + j] + p[0 + i][0 + j] + p[0 + i][1 + j] - p[2 + i][1 + j] - p[2 + i][2 + j] - p[1 + i][2 + j]);
    const float g_90 = abs(p[0 + i][0 + j] + p[1 + i][0 + j] + p[2 + i][0 + j] - p[0 + i][2 + j] - p[1 + i][2 + j] - p[2 + i][2 + j]);
    const float g_135 = abs(p[1 + i][0 + j] + p[2 + i][0 + j] + p[2 + i][1 + j] - p[0 + i][1 + j] - p[0 + i][2 + j] - p[1 + i][2 + j]);

    const float g_0_90_max = max(g_0, g_90);
    const float g_0_90_min = min(g_0, g_90);
    const float g_45_135_max = max(g_45, g_135);
    const float g_45_135_min = min(g_45, g_135);

    if (g_0_90_max + g_45_135_max == 0)
        return vec4(0);

    float e_0_90 = min(g_0_90_max / (g_0_90_max + g_45_135_max), 1.0f);
    float e_45_135 = 1.0f - e_0_90;

    bool c_0_90 = (g_0_90_max > (g_0_90_min * kDetectRatio)) && (g_0_90_max > kDetectThres) && (g_0_90_max > g_45_135_min);
    bool c_45_135 = (g_45_135_max > (g_45_135_min * kDetectRatio)) && (g_45_135_max > kDetectThres) && (g_45_135_max > g_0_90_min);
    bool c_g_0_90 = g_0_90_max == g_0;
    bool c_g_45_135 = g_45_135_max == g_45;

    float f_e_0_90 = (c_0_90 && c_45_135) ? e_0_90 : 1.0f;
    float f_e_45_135 = (c_0_90 && c_45_135) ? e_45_135 : 1.0f;

    float weight_0 = (c_0_90 && c_g_0_90) ? f_e_0_90 : 0.0f;
    float weight_90 = (c_0_90 && !c_g_0_90) ? f_e_0_90 : 0.0f;
    float weight_45 = (c_45_135 && c_g_45_135) ? f_e_45_135 : 0.0f;
    float weight_135 = (c_45_135 && !c_g_45_135) ? f_e_45_135 : 0.0f;

    return vec4(weight_0, weight_90, weight_45, weight_135);
}

// The six taps of one phase (LoadFilterBanksSh: texel 0 holds taps 0-3, texel 1 taps 4-5).
void coefs(sampler2D bank, int phase, out float c[6])
{
    vec4 a = texelFetch(bank, ivec2(0, phase), 0);
    vec4 b = texelFetch(bank, ivec2(1, phase), 0);
    c[0] = a.x; c[1] = a.y; c[2] = a.z; c[3] = a.w; c[4] = b.x; c[5] = b.y;
}

float CalcLTI(float p0, float p1, float p2, float p3, float p4, float p5, int phase_index)
{
    const bool selector = (phase_index <= kPhaseCount / 2);
    float sel = selector ? p0 : p3;
    const float a_min = min(min(p1, p2), sel);
    const float a_max = max(max(p1, p2), sel);
    sel = selector ? p2 : p5;
    const float b_min = min(min(p3, p4), sel);
    const float b_max = max(max(p3, p4), sel);

    const float a_cont = a_max - a_min;
    const float b_cont = b_max - b_min;

    const float cont_ratio = max(a_cont, b_cont) / (min(a_cont, b_cont) + kEps);
    return (1.0f - saturate((cont_ratio - kMinContrastRatio) * kRatioNorm)) * kContrastBoost;
}

float EvalPoly6(const float pxl[6], int phase_int)
{
    float cs[6], cu[6];
    coefs(coef_scaler, phase_int, cs);
    coefs(coef_usm, phase_int, cu);
    float y = 0.f;
    for (int i = 0; i < 6; ++i)
        y += cs[i] * pxl[i];
    float y_usm = 0.f;
    for (int i = 0; i < 6; ++i)
        y_usm += cu[i] * pxl[i];

    // a piece-wise ramp based on luma
    const float y_scale = 1.0f - saturate((y - kSharpStartY) * kSharpScaleY);
    // scale the ramp to sharpen as a function of luma
    const float y_sharpness = y_scale * kSharpStrengthScale + kSharpStrengthMin;
    y_usm *= y_sharpness;
    // scale the ramp to limit USM as a function of luma
    const float y_sharpness_limit = (y_scale * kSharpLimitScale + kSharpLimitMin) * y;
    y_usm = min(y_sharpness_limit, max(-y_sharpness_limit, y_usm));
    // reduce ringing
    y_usm *= CalcLTI(pxl[0], pxl[1], pxl[2], pxl[3], pxl[4], pxl[5], phase_int);

    return y + y_usm;
}

float FilterNormal(const float p[6][6], int phase_x_frac_int, int phase_y_frac_int)
{
    float cy[6], cx[6];
    coefs(coef_scaler, phase_y_frac_int, cy);
    coefs(coef_scaler, phase_x_frac_int, cx);
    float h_acc = 0.0f;
    for (int j = 0; j < 6; ++j)
    {
        float v_acc = 0.0f;
        for (int i = 0; i < 6; ++i)
            v_acc += p[i][j] * cy[i];
        h_acc += v_acc * cx[j];
    }
    return h_acc;
}

float AddDirFilters(float p[6][6], float phase_x_frac, float phase_y_frac, int phase_x_frac_int, int phase_y_frac_int, vec4 w)
{
    float f = 0;
    if (w.x > 0.0f)
    {
        // 0 deg filter
        float interp0Deg[6];
        for (int i = 0; i < 6; ++i)
            interp0Deg[i] = mix(p[i][2], p[i][3], phase_x_frac);
        f += EvalPoly6(interp0Deg, phase_y_frac_int) * w.x;
    }
    if (w.y > 0.0f)
    {
        // 90 deg filter
        float interp90Deg[6];
        for (int i = 0; i < 6; ++i)
            interp90Deg[i] = mix(p[2][i], p[3][i], phase_y_frac);
        f += EvalPoly6(interp90Deg, phase_x_frac_int) * w.y;
    }
    if (w.z > 0.0f)
    {
        // 45 deg filter
        float pphase_b45 = 0.5f + 0.5f * (phase_x_frac - phase_y_frac);

        float temp_interp45Deg[7];
        temp_interp45Deg[1] = mix(p[2][1], p[1][2], pphase_b45);
        temp_interp45Deg[3] = mix(p[3][2], p[2][3], pphase_b45);
        temp_interp45Deg[5] = mix(p[4][3], p[3][4], pphase_b45);
        {
            pphase_b45 = pphase_b45 - 0.5f;
            float a = (pphase_b45 >= 0.f) ? p[0][2] : p[2][0];
            float b = (pphase_b45 >= 0.f) ? p[1][3] : p[3][1];
            float c = (pphase_b45 >= 0.f) ? p[2][4] : p[4][2];
            float d = (pphase_b45 >= 0.f) ? p[3][5] : p[5][3];
            temp_interp45Deg[0] = mix(p[1][1], a, abs(pphase_b45));
            temp_interp45Deg[2] = mix(p[2][2], b, abs(pphase_b45));
            temp_interp45Deg[4] = mix(p[3][3], c, abs(pphase_b45));
            temp_interp45Deg[6] = mix(p[4][4], d, abs(pphase_b45));
        }

        float interp45Deg[6];
        float pphase_p45 = phase_x_frac + phase_y_frac;
        if (pphase_p45 >= 1)
        {
            for (int i = 0; i < 6; i++)
                interp45Deg[i] = temp_interp45Deg[i + 1];
            pphase_p45 = pphase_p45 - 1;
        }
        else
        {
            for (int i = 0; i < 6; i++)
                interp45Deg[i] = temp_interp45Deg[i];
        }

        f += EvalPoly6(interp45Deg, int(pphase_p45 * 64)) * w.z;
    }
    if (w.w > 0.0f)
    {
        // 135 deg filter
        float pphase_b135 = 0.5f * (phase_x_frac + phase_y_frac);

        float temp_interp135Deg[7];
        temp_interp135Deg[1] = mix(p[3][1], p[4][2], pphase_b135);
        temp_interp135Deg[3] = mix(p[2][2], p[3][3], pphase_b135);
        temp_interp135Deg[5] = mix(p[1][3], p[2][4], pphase_b135);
        {
            pphase_b135 = pphase_b135 - 0.5f;
            float a = (pphase_b135 >= 0.f) ? p[5][2] : p[3][0];
            float b = (pphase_b135 >= 0.f) ? p[4][3] : p[2][1];
            float c = (pphase_b135 >= 0.f) ? p[3][4] : p[1][2];
            float d = (pphase_b135 >= 0.f) ? p[2][5] : p[0][3];
            temp_interp135Deg[0] = mix(p[4][1], a, abs(pphase_b135));
            temp_interp135Deg[2] = mix(p[3][2], b, abs(pphase_b135));
            temp_interp135Deg[4] = mix(p[2][3], c, abs(pphase_b135));
            temp_interp135Deg[6] = mix(p[1][4], d, abs(pphase_b135));
        }

        float interp135Deg[6];
        float pphase_p135 = 1 + (phase_x_frac - phase_y_frac);
        if (pphase_p135 >= 1)
        {
            for (int i = 0; i < 6; ++i)
                interp135Deg[i] = temp_interp135Deg[i + 1];
            pphase_p135 = pphase_p135 - 1;
        }
        else
        {
            for (int i = 0; i < 6; ++i)
                interp135Deg[i] = temp_interp135Deg[i];
        }

        f += EvalPoly6(interp135Deg, int(pphase_p135 * 64)) * w.w;
    }
    return f;
}

// A source index as NVScaler's tile reads it (see the quirk below).
int index(int k, int last) { return k <= -2 ? last : clamp(k, 0, last); }

// NVScaler's work for one output pixel (dstX, dstY).
vec4 nis(ivec2 dst)
{
    const float srcX = (0.5f + dst.x) * kScaleX - 0.5f;
    const float srcY = (0.5f + dst.y) * kScaleY - 0.5f;
    const int ix = int(floor(srcX));
    const int iy = int(floor(srcY));
    const float fx = srcX - floor(srcX);
    const float fy = srcY - floor(srcY);
    const int fx_int = int(fx * kPhaseCount);
    const int fy_int = int(fy * kPhaseCount);

    // the 6 x 6 luma around: p[i][j] is source row iy - 2 + i, column ix - 2 + j (the tile of
    // NVScaler at py, px), read at texel centres with the clamped linear sampler as there.
    // Upstream quirk, kept so the pictures match: in NIS_Scaler.h the tile coordinate is
    // srcBlockStartX + px + kShift with srcBlockStartX an int and px a uint, so for the blocks on
    // the left (top) edge, where srcBlockStartX (Y) is -1, the first 2 x 2 load (px = 0) wraps to
    // about 4e9 and the clamped sampler reads the last column (row) for the first two tile
    // columns (rows), source indices -3 and -2, instead of the first. index() reproduces that.
    const ivec2 last = textureSize(in_texture, 0) - 1;
    float p[6][6];
#ifdef NIS_FRAG_GATHER
    for (int i = 0; i < 6; i += 2)
        for (int j = 0; j < 6; j += 2)
        {
            // the corner shared by texels (ix - 2 + j, iy - 2 + i) and (+1, +1)
            const vec2 t = vec2(float(ix - 1 + j) * kSrcNormX, float(iy - 1 + i) * kSrcNormY);
            const vec4 sr = textureGather(in_texture, t, 0);
            const vec4 sg = textureGather(in_texture, t, 1);
            const vec4 sb = textureGather(in_texture, t, 2);
            p[i][j] = getY(vec3(sr.w, sg.w, sb.w));
            p[i][j + 1] = getY(vec3(sr.z, sg.z, sb.z));
            p[i + 1][j] = getY(vec3(sr.x, sg.x, sb.x));
            p[i + 1][j + 1] = getY(vec3(sr.y, sg.y, sb.y));
        }
    if (ix <= 0 || iy <= 0) // (the first two output columns or rows only)
        for (int i = 0; i < 6; ++i)
            for (int j = 0; j < 6; ++j)
                if (ix - 2 + j <= -2 || iy - 2 + i <= -2)
                    p[i][j] = getY(texelFetch(in_texture, ivec2(index(ix - 2 + j, last.x), index(iy - 2 + i, last.y)), 0).rgb);
#else
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 6; ++j)
            p[i][j] = getY(texelFetch(in_texture, ivec2(index(ix - 2 + j, last.x), index(iy - 2 + i, last.y)), 0).rgb);
#endif

    // the edge map of the 2 x 2 source pixels around (NVScaler: edge[i][j] = shEdgeMap at
    // py + i, px + j, each from the 3 x 3 luma around source pixel (iy + i, ix + j))
    float q[4][4];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            q[i][j] = p[1 + i][1 + j];
    vec4 e00 = GetEdgeMap(q, 0, 0), e01 = GetEdgeMap(q, 0, 1), e10 = GetEdgeMap(q, 1, 0), e11 = GetEdgeMap(q, 1, 1);
    const vec4 w = mix(mix(e00, e01, fx), mix(e10, e11, fx), fy);

    // weight for luma
    const float baseWeight = 1.0f - w.x - w.y - w.z - w.w;
    // final luma is a weighted product of directional & normal filters
    float opY = 0;
    opY += FilterNormal(p, fx_int, fy_int) * baseWeight;
    opY += AddDirFilters(p, fx, fy, fx_int, fy_int, w);

    // bilinear tap for chroma, then the luma correction
    vec4 op = textureLod(in_texture, vec2((srcX + 0.5f) * kSrcNormX, (srcY + 0.5f) * kSrcNormY), 0.0);
    const float corr = opY - getY(op.xyz);
    op.xyz += corr;
    return op;
}

void main()
{
#ifdef FRAGMENT
    shown = nis(ivec2(gl_FragCoord.xy));
#else
    const uvec2 g = gl_GlobalInvocationID.xy;
    if (g.x >= kOutputViewportWidth || g.y >= kOutputViewportHeight) return;
    imageStore(out_texture, ivec2(g), nis(ivec2(g)));
#endif
}

// Void-extent test cases for the TMU: textures of void-extent and ordinary LDR blocks, with
// the expected texels from full astcenc 5.3.0 (LDR profile, linear F16 / sRGB U8 decode).
//   astcve_gen OUT.bin   [VE_REWRITE=1: replace LDR void extents by ordinary blocks (test)]
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include <string>
#include "astcenc.h"
#include "../ve_rewrite.h"

struct Case { std::string name; unsigned bw, bh, srgb, nbx, nby; std::vector<uint8_t> blocks; };

static void void_extent(uint8_t *b, const uint16_t c[4], bool extents) {
    uint64_t lo = 0x1FC | (3ull << 10);
    if (extents) {
        uint64_t sl = 0, sh = 6000, tl = 0, th = 7000;
        lo |= sl << 12 | sh << 25 | tl << 38 | th << 51;
    } else {
        lo |= ~0ull << 12;
    }
    memcpy(b, &lo, 8);
    for (int i = 0; i < 4; i++) { b[8 + 2 * i] = c[i] & 0xff; b[9 + 2 * i] = c[i] >> 8; }
}

static std::vector<uint8_t> encode_gradient(unsigned bw, unsigned bh, bool srgb, int seed) {
    astcenc_config cfg;
    astcenc_config_init(srgb ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR, bw, bh, 1, ASTCENC_PRE_MEDIUM, 0, &cfg);
    astcenc_context *ctx; astcenc_context_alloc(&cfg, 1, &ctx);
    std::vector<uint8_t> px(bw * bh * 4);
    for (unsigned y = 0; y < bh; y++) for (unsigned x = 0; x < bw; x++) {
        uint8_t *p = &px[(y * bw + x) * 4];
        p[0] = (x * 255 / bw + seed * 40) & 255; p[1] = y * 255 / bh; p[2] = (seed * 90) & 255; p[3] = 255 - x * 8;
    }
    void *slices[1] = { px.data() };
    astcenc_image img = { bw, bh, 1, ASTCENC_TYPE_U8, slices };
    astcenc_swizzle sw = { ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A };
    std::vector<uint8_t> out(16);
    astcenc_compress_image(ctx, &img, &sw, out.data(), 16, 0);
    astcenc_context_free(ctx);
    return out;
}

static uint16_t float_to_half(float f) {
    uint32_t x; memcpy(&x, &f, 4);
    uint32_t sign = (x >> 16) & 0x8000; int e = ((x >> 23) & 255) - 127 + 15; uint32_t m = x & 0x7fffff;
    if (e <= 0) return sign;
    if (e >= 31) return sign | 0x7c00;
    uint32_t h = sign | (e << 10) | (m >> 13);
    if ((m >> 12) & 1) h++;
    return h;
}

static std::vector<uint8_t> encode_hdr(unsigned bw, unsigned bh, int seed) {
    astcenc_config cfg;
    astcenc_config_init(ASTCENC_PRF_HDR, bw, bh, 1, ASTCENC_PRE_MEDIUM, 0, &cfg);
    astcenc_context *ctx; astcenc_context_alloc(&cfg, 1, &ctx);
    std::vector<float> px(bw * bh * 4);
    for (unsigned y = 0; y < bh; y++) for (unsigned x = 0; x < bw; x++) {
        float *p = &px[(y * bw + x) * 4];
        p[0] = 0.25f + 7.5f * x / bw + seed; p[1] = 0.01f + 3.0f * y / bh; p[2] = 1.5f + seed * 0.5f; p[3] = seed & 1 ? 1.0f : 0.5f + 0.4f * x / bw;
    }
    void *slices[1] = { px.data() };
    astcenc_image img = { bw, bh, 1, ASTCENC_TYPE_F32, slices };
    astcenc_swizzle sw = { ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A };
    std::vector<uint8_t> out(16);
    astcenc_compress_image(ctx, &img, &sw, out.data(), 16, 0);
    astcenc_context_free(ctx);
    return out;
}

static float srgb_to_linear(float v) { return v <= 0.04045f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f); }

static float half_to_float(uint16_t h) {
    int e = (h >> 10) & 31, m = h & 1023;
    float v = e == 0 ? ldexpf((float)m, -24) : e == 31 ? INFINITY : ldexpf((float)(m | 1024), e - 25);
    return h & 0x8000 ? -v : v;
}

static std::vector<float> decode(const Case &c) {
    unsigned w = c.nbx * c.bw, h = c.nby * c.bh;
    astcenc_config cfg;
    // srgb tag: 0 linear, 1 sRGB, 2 HDR, 3 linear with decode_unorm8 (EXT_texture_compression_astc_decode_mode RGBA8)
    astcenc_config_init(c.srgb == 2 ? ASTCENC_PRF_HDR : c.srgb == 1 ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR, c.bw, c.bh, 1, ASTCENC_PRE_FASTEST,
                        ASTCENC_FLG_DECOMPRESS_ONLY | (c.srgb == 3 ? ASTCENC_FLG_USE_DECODE_UNORM8 : 0), &cfg);
    astcenc_context *ctx; astcenc_context_alloc(&cfg, 1, &ctx);
    std::vector<float> f(w * h * 4);
    astcenc_swizzle sw = { ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A };
    if (c.srgb == 1) {
        std::vector<uint8_t> u(w * h * 4); void *s[1] = { u.data() };
        astcenc_image img = { w, h, 1, ASTCENC_TYPE_U8, s };
        astcenc_decompress_image(ctx, c.blocks.data(), c.blocks.size(), &img, &sw, 0);
        for (size_t i = 0; i < u.size(); i++) f[i] = (i % 4 == 3) ? u[i] / 255.0f : srgb_to_linear(u[i] / 255.0f);
    } else if (c.srgb == 3) {
        std::vector<uint8_t> u(w * h * 4); void *s[1] = { u.data() };
        astcenc_image img = { w, h, 1, ASTCENC_TYPE_U8, s };
        astcenc_decompress_image(ctx, c.blocks.data(), c.blocks.size(), &img, &sw, 0);
        for (size_t i = 0; i < u.size(); i++) f[i] = u[i] / 255.0f;
    } else {
        std::vector<uint16_t> u(w * h * 4); void *s[1] = { u.data() };
        astcenc_image img = { w, h, 1, ASTCENC_TYPE_F16, s };
        astcenc_decompress_image(ctx, c.blocks.data(), c.blocks.size(), &img, &sw, 0);
        for (size_t i = 0; i < u.size(); i++) f[i] = half_to_float(u[i]);
    }
    astcenc_context_free(ctx);
    return f;
}

int main(int argc, char **argv) {
    static const uint16_t colours[][4] = {
        {0x8000, 0x4000, 0xffff, 0xffff}, {0, 0, 0, 0xffff}, {0xffff, 0xffff, 0xffff, 0xffff},
        {0x1234, 0x5678, 0x9abc, 0xdef0}, {0xffff, 0, 0, 0xffff}, {0, 0xffff, 0, 0xffff},
        {0, 0, 0xffff, 0xffff}, {0x8080, 0x8080, 0x8080, 0x8080}, {3, 2, 1, 0}, {0x00ff, 0x7f7f, 0xff00, 0x4000},
    };
    static const unsigned fp[][2] = { {4, 4}, {5, 5}, {6, 6}, {8, 8}, {10, 10}, {12, 12}, {8, 5}, {12, 10} };
    const bool rewrite = getenv("VE_REWRITE") != nullptr;
    std::vector<Case> cases;
    if (getenv("VE_HDR")) {
        // HDR blocks sampled through the LDR enum: what does the TMU return?
        static const uint8_t endpoints[16] = {0x32,0x62,0xb8,0xf3,0x2c,0xf6,0xef,0x92,0x0b,0x73,0xed,0x26,0xb4,0xa3,0x7c,0x22};
        static const float hv[][4] = {{2.0f, 0.5f, 8.0f, 1.0f}, {0.25f, 1.0f, 1.5f, 0.75f}, {100.0f, 0.001f, 3.0f, 1.0f}};
        for (auto &f : fp) for (int k = 0; k < 3; k++) {
            Case c{ "", f[0], f[1], 2, 2, 2, std::vector<uint8_t>(64) };
            char nm[64]; snprintf(nm, sizeof nm, "hdr.%ux%u.k%d", f[0], f[1], k); c.name = nm;
            // blocks: HDR void extent, HDR gradient, HDR gradient (or the endpoint block at 4x4), LDR void extent
            uint64_t lo = 0x1FC | (1u << 9) | (3ull << 10) | (~0ull << 12); memcpy(&c.blocks[0], &lo, 8);
            for (int i = 0; i < 4; i++) { uint16_t h = float_to_half(hv[k][i]); c.blocks[8 + 2 * i] = h & 255; c.blocks[9 + 2 * i] = h >> 8; }
            auto g0 = encode_hdr(f[0], f[1], k); memcpy(&c.blocks[16], g0.data(), 16);
            if (f[0] == 4 && f[1] == 4) memcpy(&c.blocks[32], endpoints, 16);
            else { auto g1 = encode_hdr(f[0], f[1], k + 1); memcpy(&c.blocks[32], g1.data(), 16); }
            void_extent(&c.blocks[48], colours[k], false);
            cases.push_back(c);
        }
    } else {
    const bool u8 = getenv("VE_UNORM8") != nullptr;  // linear cases, sampled as decode-mode RGBA8
    for (unsigned srgb = 0; srgb < (u8 ? 1u : 2u); srgb++)
        for (auto &f : fp)
            for (unsigned ext = 0; ext < 2; ext++)
                for (unsigned k = 0; k < sizeof colours / sizeof colours[0]; k++) {
                    Case c{ "", f[0], f[1], u8 ? 3u : srgb, 2, 2, std::vector<uint8_t>(64) };
                    char nm[64];
                    snprintf(nm, sizeof nm, "%s.%ux%u.%s.c%u", u8 ? "u8" : srgb ? "srgb" : "lin", f[0], f[1], ext ? "ext" : "noext", k);
                    c.name = nm;
                    // blocks: VE, normal, normal, VE  (mixed in one texture)
                    void_extent(&c.blocks[0], colours[k], ext);
                    auto n0 = encode_gradient(f[0], f[1], srgb, k), n1 = encode_gradient(f[0], f[1], srgb, k + 3);
                    memcpy(&c.blocks[16], n0.data(), 16); memcpy(&c.blocks[32], n1.data(), 16);
                    void_extent(&c.blocks[48], colours[(k + 1) % 10], ext);
                    cases.push_back(c);
                }
    }
    FILE *o = fopen(argv[1], "wb");
    unsigned n = cases.size(); fwrite(&n, 4, 1, o);
    unsigned changed = 0, bad = 0;
    for (auto &c : cases) {
        std::vector<float> want = decode(c);  // expected from the original blocks
        if (rewrite) {
            for (unsigned b = 0; b < c.nbx * c.nby; b++)
                changed += util_astc_rewrite_ldr_void_extent(&c.blocks[b * 16], c.bw, c.bh, c.srgb);
            std::vector<float> got = decode(c);  // the rewritten blocks must decode the same
            for (size_t i = 0; i < want.size(); i++)
                if (c.srgb == 1 ? got[i] != want[i] : lrintf(got[i] * 255.0f) != lrintf(want[i] * 255.0f)) { if (!bad++) fprintf(stderr, "REWRITE MISMATCH %s texel %zu %g vs %g\n", c.name.c_str(), i / 4, got[i], want[i]); }
        }
        char nm[32] = {0}; strncpy(nm, c.name.c_str(), 31);
        fwrite(nm, 32, 1, o);
        unsigned hd[5] = { c.bw, c.bh, c.srgb, c.nbx, c.nby }; fwrite(hd, 4, 5, o);
        fwrite(c.blocks.data(), 1, c.blocks.size(), o);
        fwrite(want.data(), 4, want.size(), o);
    }
    fclose(o);
    printf("VEGEN cases=%u%s", n, rewrite ? "" : "\n");
    if (rewrite) printf(" rewritten=%u decode_mismatch=%u\n", changed, bad);
    return bad != 0;
}

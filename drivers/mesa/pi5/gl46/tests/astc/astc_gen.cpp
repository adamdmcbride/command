// Oracle for texcompress_astc_full tests, built against the FULL astcenc.
// Writes OUT/cases.bin: for each case a header, the blocks, the per-block HDR
// flag from astcenc_get_block_info(), and astcenc's own decode (F16 and U8).
//   astc_gen OUT
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include "astcenc.h"

static unsigned long long rng = 0x9E3779B97F4A7C15ull;
static unsigned rnd() { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (unsigned)rng; }

struct hdr { unsigned bw, bh, bd, w, h, d, srgb, nblocks; };

static void emit(FILE *f, astcenc_profile prof, unsigned bw, unsigned bh, unsigned bd,
                 unsigned w, unsigned h, unsigned d, const std::vector<uint8_t> &blocks)
{
    // Block info from a decompress-only context: a compressor context keeps
    // only the block modes its preset searches and reports the rest as error
    // blocks, which a decoder does not.
    astcenc_config cfg;
    astcenc_config_init(prof, bw, bh, bd, ASTCENC_PRE_FASTEST, ASTCENC_FLG_DECOMPRESS_ONLY, &cfg);
    astcenc_context *ctx;
    if (astcenc_context_alloc(&cfg, 1, &ctx) != ASTCENC_SUCCESS) { puts("ctx fail"); exit(1); }
    hdr hd = { bw, bh, bd, w, h, d, prof == ASTCENC_PRF_LDR_SRGB, (unsigned)(blocks.size() / 16) };
    fwrite(&hd, sizeof hd, 1, f);
    fwrite(blocks.data(), 1, blocks.size(), f);
    for (unsigned i = 0; i < hd.nblocks; i++) {
        astcenc_block_info info;
        astcenc_get_block_info(ctx, &blocks[i * 16], &info);
        // get_block_info() returns early for constant blocks without setting
        // is_hdr_block; a valid void extent with its HDR bit (bit 9) is FP16.
        uint8_t flag = info.is_hdr_block ||
                       (info.is_constant_block && ((blocks[i * 16 + 1] >> 1) & 1));
        fwrite(&flag, 1, 1, f);
    }
    for (int f16 = 1; f16 >= 0; f16--) {
        astcenc_profile p2 = hd.srgb ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_HDR;
        astcenc_config c2; astcenc_config_init(p2, bw, bh, bd, ASTCENC_PRE_FASTEST, ASTCENC_FLG_DECOMPRESS_ONLY, &c2);
        astcenc_context *x2; astcenc_context_alloc(&c2, 1, &x2);
        size_t texel = f16 ? 8 : 4, slice = (size_t)w * h * texel;
        std::vector<uint8_t> out(slice * d);
        std::vector<void *> sl(d);
        for (unsigned z = 0; z < d; z++) sl[z] = &out[z * slice];
        astcenc_image img = { w, h, d, f16 ? ASTCENC_TYPE_F16 : ASTCENC_TYPE_U8, sl.data() };
        astcenc_swizzle swz = { ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A };
        if (astcenc_decompress_image(x2, blocks.data(), blocks.size(), &img, &swz, 0) != ASTCENC_SUCCESS) { puts("dec fail"); exit(1); }
        fwrite(out.data(), 1, out.size(), f);
        astcenc_context_free(x2);
    }
    astcenc_context_free(ctx);
}

static std::vector<uint8_t> encode(astcenc_profile prof, unsigned bw, unsigned bh, unsigned bd,
                                   unsigned w, unsigned h, unsigned d, bool hdr)
{
    astcenc_config cfg;
    astcenc_config_init(prof, bw, bh, bd, ASTCENC_PRE_FAST, 0, &cfg);
    astcenc_context *ctx; astcenc_context_alloc(&cfg, 1, &ctx);
    std::vector<float> px((size_t)w * h * d * 4);
    for (size_t i = 0; i < px.size(); i++) {
        float u = (rnd() % 10000) / 10000.0f;
        px[i] = hdr ? (i % 4 == 3 ? 1.0f : u * u * 60.0f) : u;
    }
    std::vector<void *> sl(d);
    for (unsigned z = 0; z < d; z++) sl[z] = &px[(size_t)z * w * h * 4];
    astcenc_image img = { w, h, d, ASTCENC_TYPE_F32, sl.data() };
    astcenc_swizzle swz = { ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A };
    size_t nb = (size_t)((w + bw - 1) / bw) * ((h + bh - 1) / bh) * ((d + bd - 1) / bd);
    std::vector<uint8_t> out(nb * 16);
    if (astcenc_compress_image(ctx, &img, &swz, out.data(), out.size(), 0) != ASTCENC_SUCCESS) { puts("enc fail"); exit(1); }
    astcenc_context_free(ctx);
    return out;
}

int main(int argc, char **argv)
{
    char path[512]; snprintf(path, sizeof path, "%s/cases.bin", argv[1]);
    FILE *f = fopen(path, "wb");
    const unsigned sizes2d[][2] = { {4,4},{5,4},{5,5},{6,5},{6,6},{8,5},{8,6},{8,8},{10,5},{10,6},{10,8},{10,10},{12,10},{12,12} };
    const unsigned sizes3d[][3] = { {3,3,3},{4,3,3},{4,4,3},{4,4,4},{5,4,4},{5,5,4},{5,5,5},{6,5,5},{6,6,5},{6,6,6} };
    unsigned cases = 0;
    // Random raw blocks: every layout, including mixed-mode multi-partition.
    for (auto &s : sizes2d) {
        std::vector<uint8_t> b(16 * 4096);
        for (auto &x : b) x = (uint8_t)rnd();
        emit(f, ASTCENC_PRF_HDR, s[0], s[1], 1, s[0] * 64, s[1] * 64, 1, b); cases++;
    }
    for (auto &s : sizes3d) {
        std::vector<uint8_t> b(16 * 512);
        for (auto &x : b) x = (uint8_t)rnd();
        emit(f, ASTCENC_PRF_HDR, s[0], s[1], s[2], s[0] * 8, s[1] * 8, s[2] * 8, b); cases++;
    }
    // Encoded images: HDR and LDR, 2D and 3D, with partial edge blocks.
    for (int i = 0; i < 4; i++) {
        auto &s = sizes2d[(i * 5) % 14];
        unsigned w = 37 + i * 11, h = 29 + i * 7;
        emit(f, ASTCENC_PRF_HDR, s[0], s[1], 1, w, h, 1, encode(ASTCENC_PRF_HDR, s[0], s[1], 1, w, h, 1, true)); cases++;
        emit(f, ASTCENC_PRF_LDR, s[0], s[1], 1, w, h, 1, encode(ASTCENC_PRF_LDR, s[0], s[1], 1, w, h, 1, false)); cases++;
        emit(f, ASTCENC_PRF_LDR_SRGB, s[0], s[1], 1, w, h, 1, encode(ASTCENC_PRF_LDR_SRGB, s[0], s[1], 1, w, h, 1, false)); cases++;
        auto &t = sizes3d[(i * 3) % 10];
        unsigned dw = 13 + i, dh = 11 + i, dd = 7 + i;
        emit(f, ASTCENC_PRF_HDR, t[0], t[1], t[2], dw, dh, dd, encode(ASTCENC_PRF_HDR, t[0], t[1], t[2], dw, dh, dd, true)); cases++;
        emit(f, ASTCENC_PRF_LDR, t[0], t[1], t[2], dw, dh, dd, encode(ASTCENC_PRF_LDR, t[0], t[1], t[2], dw, dh, dd, false)); cases++;
    }
    fclose(f);
    printf("GEN %u cases\n", cases);
    return 0;
}

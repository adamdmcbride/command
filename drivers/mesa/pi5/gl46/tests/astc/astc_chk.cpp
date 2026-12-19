// Checks texcompress_astc_full (decompress-only astcenc) against astc_gen's
// oracle: per-block HDR flags and decoded texels (F16 and U8, bit-exact).
// Also checks that LDR-encoded images report no HDR block.
//   astc_chk OUT
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "texcompress_astc_full.h"

struct hdr { unsigned bw, bh, bd, w, h, d, srgb, nblocks; };

int main(int argc, char **argv)
{
    char path[512]; snprintf(path, sizeof path, "%s/cases.bin", argv[1]);
    FILE *f = fopen(path, "rb");
    if (!f) { puts("no cases"); return 2; }
    unsigned cases = 0, bad = 0;
    unsigned long long blocks_checked = 0, hdr_blocks = 0;
    hdr hd;
    while (fread(&hd, sizeof hd, 1, f) == 1) {
        std::vector<uint8_t> b(hd.nblocks * 16), flags(hd.nblocks);
        fread(b.data(), 1, b.size(), f);
        fread(flags.data(), 1, flags.size(), f);
        size_t n16 = (size_t)hd.w * hd.h * hd.d * 8, n8 = (size_t)hd.w * hd.h * hd.d * 4;
        std::vector<uint8_t> ref16(n16), ref8(n8), got16(n16), got8(n8);
        fread(ref16.data(), 1, n16, f);
        fread(ref8.data(), 1, n8, f);
        cases++;
        unsigned mism = 0;
        for (unsigned i = 0; i < hd.nblocks; i++) {
            bool g = util_astc_block_is_hdr(&b[i * 16], hd.bw, hd.bh, hd.bd);
            blocks_checked++; hdr_blocks += flags[i];
            if (g != (bool)flags[i]) {
                if (!mism) printf("FLAG case %u block %u: got %d oracle %d\n", cases, i, g, flags[i]);
                mism++;
            }
        }
        unsigned bx = (hd.w + hd.bw - 1) / hd.bw, by = (hd.h + hd.bh - 1) / hd.bh, bz = (hd.d + hd.bd - 1) / hd.bd;
        bool any = util_astc_has_hdr(b.data(), bx * 16, (size_t)bx * by * 16, bx, by, bz, hd.bw, hd.bh, hd.bd);
        bool any_ref = false;
        for (auto x : flags) any_ref |= x;
        if (any != any_ref) { printf("HAS case %u: got %d oracle %d\n", cases, any, any_ref); mism++; }
        bool ok16 = util_astc_decode(b.data(), bx * 16, (size_t)bx * by * 16, hd.w, hd.h, hd.d,
                                     hd.bw, hd.bh, hd.bd, hd.srgb, true, got16.data(),
                                     (size_t)hd.w * 8, (size_t)hd.w * hd.h * 8);
        bool ok8 = util_astc_decode(b.data(), bx * 16, (size_t)bx * by * 16, hd.w, hd.h, hd.d,
                                    hd.bw, hd.bh, hd.bd, hd.srgb, false, got8.data(),
                                    (size_t)hd.w * 4, (size_t)hd.w * hd.h * 4);
        if (!ok16 || !ok8 || got16 != ref16 || got8 != ref8) {
            printf("DECODE case %u (%ux%ux%u %ux%ux%u srgb %u): ok16 %d ok8 %d same16 %d same8 %d\n",
                   cases, hd.bw, hd.bh, hd.bd, hd.w, hd.h, hd.d, hd.srgb, ok16, ok8,
                   got16 == ref16, got8 == ref8);
            mism++;
        }
        if (mism) bad++;
    }
    printf("ASTCCHK %s cases=%u bad=%u blocks=%llu hdr_blocks=%llu\n", bad ? "FAIL" : "PASS",
           cases, bad, blocks_checked, hdr_blocks);
    return bad != 0;
}

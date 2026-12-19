// Prints one HDR-endpoint 4x4 ASTC block (not a void extent) from cases.bin and
// its RGBA16F decode, as C initializers for the probe.
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <set>
#include "texcompress_astc_full.h"
struct hdr { unsigned bw, bh, bd, w, h, d, srgb, nblocks; };
int main(int argc, char **argv) {
  char path[512]; snprintf(path, sizeof path, "%s/cases.bin", argv[1]);
  FILE *f = fopen(path, "rb"); hdr hd;
  while (fread(&hd, sizeof hd, 1, f) == 1) {
    std::vector<uint8_t> b(hd.nblocks * 16), fl(hd.nblocks);
    fread(b.data(), 1, b.size(), f); fread(fl.data(), 1, fl.size(), f);
    fseek(f, (long)hd.w * hd.h * hd.d * 12, SEEK_CUR);
    if (hd.bw != 4 || hd.bh != 4 || hd.bd != 1 || hd.srgb) continue;
    for (unsigned i = 0; i < hd.nblocks; i++) {
      const uint8_t *k = &b[i * 16];
      if (!fl[i] || ((k[0] | (k[1] & 1) << 8) == 0x1FC)) continue;
      uint16_t out[64];
      if (!util_astc_decode(k, 16, 16, 4, 4, 1, 4, 4, 1, false, true, out, 32, 128)) return 1;
      std::set<uint16_t> distinct(out, out + 64);
      if (distinct.size() < 8) continue;
      printf("static const unsigned char astc_hdr_block[16] = {");
      for (int j = 0; j < 16; j++) printf("%s0x%02x", j ? ", " : "", k[j]);
      printf("};\nstatic const unsigned short astc_hdr_rgba16f[64] = {");
      for (int j = 0; j < 64; j++) printf("%s0x%04x", j ? (j % 8 ? ", " : ",\n    ") : "", out[j]);
      printf("};\n");
      return 0;
    }
  }
  return 1;
}

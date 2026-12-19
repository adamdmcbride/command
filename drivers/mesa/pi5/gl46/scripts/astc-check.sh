#!/bin/bash
# 0060 check: util/texcompress_astc_full (Mesa's decompress-only astcenc) against full
# astcenc 5.3.0 as the oracle. astc_gen writes random blocks of every 2D and 3D size plus
# astcenc-encoded HDR, LDR and sRGB images, with the oracle's HDR flags and decodes;
# astc_chk checks util_astc_block_is_hdr and util_astc_decode (F16 and U8) against them.
#   astc-check.sh RUN-DIR     (Lima guest, aarch64). RUN-DIR holds astcenc/ (Godot
#   thirdparty/astcenc, ARM astc-encoder 5.3.0) and texcompress_astc_full.{cpp,h}.
set -eu
cd "${1:?dir with astcenc/ and texcompress_astc_full.cpp}"
T=$(cd "$(dirname "$0")/../tests/astc" && pwd)
D="-DASTCENC_NEON=1 -DASTCENC_SSE=0 -DASTCENC_AVX=0 -DASTCENC_POPCNT=0 -DASTCENC_F16C=0 -DASTCENC_SVE=0"
mkdir -p full dec out
for f in astcenc/*.cpp; do
  o=$(basename "$f" .cpp).o
  g++ -O2 -std=c++17 $D -w -c "$f" -o "full/$o" &
  g++ -O2 -std=c++17 $D -DASTCENC_DECOMPRESS_ONLY -w -c "$f" -o "dec/$o" &
  wait
done
g++ -O2 -std=c++17 $D -DASTCENC_DECOMPRESS_ONLY -I. -Wall -Werror -c texcompress_astc_full.cpp -o dec_wrap.o
g++ -O2 -std=c++17 $D -Iastcenc "$T/astc_gen.cpp" full/*.o -o astc_gen -lpthread
g++ -O2 -std=c++17 -I. "$T/astc_chk.cpp" dec_wrap.o dec/*.o -o astc_chk -lpthread
./astc_gen out
./astc_chk out | tail -1

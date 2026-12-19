#!/bin/bash
# M5 guest: compile astchdrprobe and run it under the no-device DRM shim (shader compile check only).
set -u
W=/mnt/command-os/work; orig=$W/gl27-1216.6Rx9HcBx; kit=$W/claude-hw/${KITRUN:-sp1}/kit-combined; A=$W/claude-hw/astc
inc=$orig/deps/usr/include dl=$orig/deps/usr/lib/aarch64-linux-gnu

D="-DASTCENC_DECOMPRESS_ONLY -DASTCENC_SVE=0 -DASTCENC_AVX=0 -DASTCENC_POPCNT=0 -DASTCENC_F16C=0 -DASTCENC_NEON=1 -DASTCENC_SSE=0"
cd $A && g++ -std=c++17 -O1 -w $D -I"$inc" -I. astchdrprobe.cpp util/texcompress_astc_luts.cpp util/texcompress_astc_full.cpp util/astcenc/astcenc_{block_sizes,color_unquantize,decompress_symbolic,entry,image,integer_sequence,mathlib,mathlib_softfloat,partition_tables,percentile_tables,quantization,symbolic_physical,weight_quant_xfer_tables}.cpp -L"$dl" -Wl,-rpath-link,"$dl" -lGLESv2 -lEGL -lpthread -o $A/astchdrprobe5 && echo BUILT || exit 2

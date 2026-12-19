#!/bin/bash
# M5 guest: compile astchdrprobe and run it under the no-device DRM shim (shader compile check only).
set -u
W=/mnt/command-os/work; orig=$W/gl27-1216.6Rx9HcBx; kit=$W/claude-hw/${KITRUN:-sp1}/kit-combined; A=$W/claude-hw/astc
inc=$orig/deps/usr/include dl=$orig/deps/usr/lib/aarch64-linux-gnu
t=$(mktemp -d /tmp/claude-hw-astc.XXXX); trap 'rm -rf "$t"' EXIT
D="-DASTCENC_DECOMPRESS_ONLY -DASTCENC_SVE=0 -DASTCENC_AVX=0 -DASTCENC_POPCNT=0 -DASTCENC_F16C=0 -DASTCENC_NEON=1 -DASTCENC_SSE=0"
cd $A && g++ -std=c++17 -O1 -w $D -I"$inc" -I. astchdrprobe.cpp util/texcompress_astc_luts.cpp util/texcompress_astc_full.cpp util/astcenc/astcenc_{block_sizes,color_unquantize,decompress_symbolic,entry,image,integer_sequence,mathlib,mathlib_softfloat,partition_tables,percentile_tables,quantization,symbolic_physical,weight_quant_xfer_tables}.cpp -L"$dl" -Wl,-rpath-link,"$dl" -lGLESv2 -lEGL -lpthread -o $t/probe || exit 2
mkdir "$t/l"; for f in "$kit"/*.so*; do ln -s "$f" "$t/l/"; done
ln -sf libEGL_mesa.so.0.0.0 "$t/l/libEGL_mesa.so.0"; ln -sf libgbm.so.1.0.0 "$t/l/libgbm.so.1"
ln -s "$(ls "$orig"/work/libexpat.so.1* | head -1)" "$t/l/libexpat.so.1"
echo '{"file_format_version":"1.0.0","ICD":{"library_path":"libEGL_mesa.so.0"}}' > "$t/v.json"
timeout 300 env __EGL_VENDOR_LIBRARY_FILENAMES="$t/v.json" MESA_SHADER_CACHE_DISABLE=true \
  LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=softpipe LD_LIBRARY_PATH="$t/l:$dl:$orig/sdk/usr/lib/aarch64-linux-gnu" env ASTC_ES31=1 ${FAST:+ASTC_FAST=1} ${PACK:+ASTC_PACK=$PACK} $t/probe "$@" 2>&1 | head -60

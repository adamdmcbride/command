#!/bin/bash
# M5 guest (aarch64): builds gltf/gltfrender.cpp against the installed Filament (build-filament.sh) with the
# LLVM 23.1.8 clang, libc++ static. Output: $K/inst/aarch64/gltfrender (copied to the Pi by push-kit.sh).
set -euo pipefail
K=/mnt/command-os/work/claude-khronos; F=$K/inst/aarch64/filament; LLVM=$K/tools/LLVM-23.1.8-Linux-ARM64; P=$K/sysroot-pi
L=$F/lib/aarch64
$LLVM/bin/clang++ -std=c++20 -O2 -stdlib=libc++ -include $K/build/aarch64/filament/filament-compat.h -I$F/include -isystem $P/usr/include \
  $K/gltf/gltfrender.cpp -o $K/inst/aarch64/gltfrender -L$P/usr/lib -Wl,-rpath-link,$P/usr/lib \
  -Wl,--start-group $L/libgltfio.a $L/libgltfio_core.a $L/libfilament.a $L/libbackend.a $L/libbluevk.a $L/libbluegl.a \
  $L/libfilabridge.a $L/libfilaflat.a $L/libfilamat.a $L/libshaders.a $L/libsmol-v.a $L/libutils.a $L/libgeometry.a \
  $L/libibl-lite.a $L/libktxreader.a $L/libimage.a $L/libbasis_transcoder.a $L/libdracodec.a $L/libmeshoptimizer.a \
  $L/libmikktspace.a $L/libstb.a $L/libuberzlib.a $L/libuberarchive.a $L/libzstd.a $L/libabseil.a $L/libperfetto.a \
  $F/lib/libwebp.a $F/lib/libwebpdemux.a $F/lib/libsharpyuv.a -Wl,--end-group \
  -static-libstdc++ -l:libc++.a -l:libc++abi.a -lEGL -lOpenGL -ldl -lpthread -lm
ls -la $K/inst/aarch64/gltfrender; echo VERDICT build-gltfrender ok

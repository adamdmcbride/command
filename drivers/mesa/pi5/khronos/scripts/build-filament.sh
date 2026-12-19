#!/bin/bash
# M5 guest (aarch64): Google Filament (glTF 2.0 PBR renderer, gltf_viewer, diffimg) with the official LLVM
# 23.1.8 release clang (Filament needs clang; libc++ linked statically, so the binaries need no new libs on the Pi).
# Third-party code (basisu, draco, ...) relied on transitive includes that libc++ 23 dropped, so every C++
# file pre-includes the common standard headers (filament-compat.h, written below).
# EGL on Linux has no SDL2 (so no gltf_viewer): the lane's own headless renderer gltf/gltfrender.cpp is built
# against the installed Filament libraries instead (build-gltfrender.sh).
# Backends: Vulkan (headless, on V3DV) and OpenGL (EGL). Output kit: filament-kit-aarch64.tar.zst.
set -euo pipefail
K=/mnt/command-os/work/claude-khronos; S=$K/src/filament; B=$K/build/aarch64/filament; L=$K/logs
LLVM=$K/tools/LLVM-23.1.8-Linux-ARM64
# EGL headers and the glvnd libEGL come from the Pi (copied into $K/sysroot-pi), as the guest has no EGL.
P=$K/sysroot-pi
# Lane fixes (gltf/filament-jit-platform.patch): (1) gltfio JIT provider built desktop-only shaders, but EGL on
# Linux runs a GLES context ("material was not built for mobile", then SIGSEGV); (2) PlatformEGL left
# EGL_SURFACE_TYPE at its WINDOW_BIT default, which surfaceless (pbuffer-only) configs never match.
git -C $S apply --check $K/gltf/filament-jit-platform.patch 2>/dev/null && git -C $S apply $K/gltf/filament-jit-platform.patch
mkdir -p $B; printf "#pragma once\n#ifdef __cplusplus\n#include <algorithm>\n#include <exception>\n#include <stdexcept>\n#include <memory>\n#include <functional>\n#include <iterator>\n#include <numeric>\n#include <limits>\n#include <cstring>\n#include <cstdint>\n#include <cmath>\n#include <string>\n#include <vector>\n#include <utility>\n#include <tuple>\n#include <mutex>\n#include <atomic>\n#endif\n" > $B/filament-compat.h
cmake -S $S -B $B -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=$LLVM/bin/clang -DCMAKE_CXX_COMPILER=$LLVM/bin/clang++ \
  "-DCMAKE_CXX_FLAGS=-include $B/filament-compat.h -isystem $P/usr/include" "-DCMAKE_C_FLAGS=-isystem $P/usr/include" "-DCMAKE_EXE_LINKER_FLAGS=-L$P/usr/lib -Wl,-rpath-link,$P/usr/lib -Wl,--as-needed -lOpenGL" "-DCMAKE_SHARED_LINKER_FLAGS=-L$P/usr/lib -Wl,-rpath-link,$P/usr/lib" -DCMAKE_AR=$LLVM/bin/llvm-ar -DCMAKE_RANLIB=$LLVM/bin/llvm-ranlib \
  -DFILAMENT_SUPPORTS_VULKAN=ON -DFILAMENT_SUPPORTS_OPENGL=ON -DFILAMENT_SUPPORTS_EGL_ON_LINUX=ON \
  -DFILAMENT_SUPPORTS_XCB=OFF -DFILAMENT_SUPPORTS_XLIB=OFF -DFILAMENT_SUPPORTS_WAYLAND=OFF \
  -DFILAMENT_SUPPORTS_WEBP_TEXTURES=ON -DFILAMENT_BUILD_TESTING=OFF -DFILAMENT_SKIP_SAMPLES=ON -DFILAMENT_SKIP_SDL2=ON -DCMAKE_INSTALL_PREFIX=$K/inst/aarch64/filament > $L/filament-cmake.log 2>&1 || { tail -30 $L/filament-cmake.log; exit 1; }
nice -n15 ninja -C $B -j${JOBS:-6} install > $L/filament-ninja.log 2>&1 || { grep -m20 -E "FAILED|error:" $L/filament-ninja.log; exit 1; }
cd $K && tar -cf - inst/aarch64/filament/bin inst/aarch64/filament/lib | zstd -q -T4 -f -o $K/filament-kit-aarch64.tar.zst
ls -la $K/filament-kit-aarch64.tar.zst; echo VERDICT build-filament ok

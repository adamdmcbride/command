#!/bin/bash
# Pi (native, nice 15): ANARI-SDK (with helide, helide_gpu = SDL3 GPU over Vulkan, the CTS python module,
# tests) and NVIDIA VisRTX's VisGL device (OpenGL / OpenGL ES over EGL). Installs into ~/claude-khronos/inst.
set -euo pipefail
K=$HOME/claude-khronos; S=$K/src; B=$K/build; I=$K/inst; L=$K/logs; J=${JOBS:-3}
fail() { grep -m15 -E "FAILED|error|CMake Error" "$1"; exit 1; }
echo "== anari-sdk"
cmake -S $S/ANARI-SDK -B $B/anari -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I -DCMAKE_PREFIX_PATH=$I \
  -DBUILD_TESTING=ON -DBUILD_EXAMPLES=ON -DBUILD_VIEWER=OFF -DBUILD_HELIDE_DEVICE=ON -DBUILD_HELIDE_GPU_DEVICE=ON \
  -DBUILD_REMOTE_DEVICE=OFF -DBUILD_CTS=ON > $L/anari-cmake.log 2>&1 || fail $L/anari-cmake.log
nice -n15 ninja -C $B/anari -j$J install > $L/anari-ninja.log 2>&1 || fail $L/anari-ninja.log
echo "== visgl"
cmake -S $S/VisRTX -B $B/visrtx -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I -DCMAKE_PREFIX_PATH=$I \
  -DVISRTX_BUILD_RTX_DEVICE=OFF -DVISRTX_BUILD_GL_DEVICE=ON > $L/visgl-cmake.log 2>&1 || fail $L/visgl-cmake.log
nice -n15 ninja -C $B/visrtx -j$J install > $L/visgl-ninja.log 2>&1 || fail $L/visgl-ninja.log
echo VERDICT build-anari ok

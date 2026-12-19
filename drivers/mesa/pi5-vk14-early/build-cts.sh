#!/bin/bash
# Build deqp-vk (Khronos Vulkan CTS) for arm64, surfaceless, into ~/vk14/cts.
set -euo pipefail
cd ~/vk14
[[ -d cts-src ]] || git clone -q --depth 1 --branch vulkan-cts-1.4.7.2 https://github.com/KhronosGroup/VK-GL-CTS cts-src
cd cts-src
[[ -d external/glslang/src ]] || python3 external/fetch_sources.py
mkdir -p ../cts-build && cd ../cts-build
cmake -G Ninja ../cts-src -DCMAKE_BUILD_TYPE=Release -DDEQP_TARGET=surfaceless -DSELECTED_BUILD_TARGETS=deqp-vk \
  -DDEQP_USE_X11=OFF -DDEQP_USE_WAYLAND=OFF -DCMAKE_C_FLAGS=-O2 -DCMAKE_CXX_FLAGS="-O1 -g0" >/dev/null
ninja -j8 deqp-vk

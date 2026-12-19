#!/bin/bash
# Pi: builds ktxvk against the KTX-Software build in ~/claude-khronos/build/ktx.
set -e; cd "$(dirname "$0")"; K=$HOME/claude-khronos; G=$K/spv/inst/aarch64/spirv/bin/glslang
for s in vs_tri.vert:vs_tri fs_tex.frag:fs_tex; do $G -V --target-env vulkan1.0 --vn ${s#*:} -o ${s#*:}.h ${s%%:*} >/dev/null; sed -i "s/^const uint32_t/static const uint32_t/" ${s#*:}.h; done
g++ -O2 -c refdec.cpp -I$K/src/KTX-Software/external/basis_universal -I$K/src/KTX-Software/lib/include -I$K/src/KTX-Software/external/dfdutils && g++ -std=c++20 -O2 -Wall -Wno-unused-function -Wno-missing-field-initializers -o ${OUT:-ktxvk} ktxvk.cpp refdec.o $K/build/ktx/lib/basisu-encoder/libbasisu_encoder.a $K/build/ktx/lib/astc-encoder/Source/libastcenc-neon-static.a -lpthread -I$K/src/KTX-Software/lib/include -I$K/src/KTX-Software/external/dfdutils -L$K/build/ktx/Release -Wl,-rpath,$K/build/ktx/Release -lktx -lvulkan -lm
echo built ${OUT:-ktxvk}

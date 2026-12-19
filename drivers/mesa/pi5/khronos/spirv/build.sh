#!/bin/bash
# Pi: builds spvpipe (Vulkan) and spvgl (GL_ARB_gl_spirv) with their built-in vertex shaders.
set -e; cd "$(dirname "$0")"; G=$HOME/claude-khronos/spv/inst/aarch64/spirv/bin/glslang
$G -V --target-env vulkan1.0 --vn vs_min -o vs_min.h vs_min.vert >/dev/null
$G -G --vn vs_min_gl -o vs_min_gl.h vs_min.vert >/dev/null
sed -i "s/^const uint32_t/static const uint32_t/" vs_min.h vs_min_gl.h
g++ -std=c++20 -O2 -Wall -Wno-missing-field-initializers -o spvpipe spvpipe.cpp -lvulkan
g++ -std=c++20 -O2 -Wall -Wno-missing-field-initializers -o spvgl spvgl.cpp -lEGL -lOpenGL
echo built spvpipe spvgl

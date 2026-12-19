#!/bin/bash
# MacBook (Command OS Intel, HasVK on Iris 5100): Slang test groups on Vulkan, through mac-run.sh --gpu
# -skip-api-detection: slang-test's render-test start-up probe reports vk "Not Supported" on HasVK although
# devices create and tests pass (checked with -show-adapter-info).
# (iris16 run lock + cooling lock + heat guard) on the installed Intel lane kit via mac-drv.sh (MACKIT).
# Usage: mac-slang-gpu.sh <group 0-5>
K=$HOME/claude-khronos; R=$K/slang; T=$R/build/x86_64/slang/Release/bin/slang-test; O=$K/logs/slang-mac; mkdir -p $O
G=( "tests/compute/ tests/render/ tests/pipeline/ tests/bindings/ tests/gpu-feature/ tests/functional/"
    "tests/bugs/ tests/current-bugs/" "tests/language-feature/"
    "tests/spirv/ tests/glsl/ tests/glsl-intrinsic/ tests/vkray/ tests/ray-tracing-2/ tests/nv-extensions/"
    "tests/autodiff/ tests/autodiff-dstdlib/ tests/neural/ tests/numerics/ tests/fp-denormal-mode/"
    "tests/hlsl-intrinsic/ tests/hlsl/ tests/cooperative-matrix/ tests/cooperative-vector/ tests/generated/" )
i=$1; cd $R/src/slang
exec $K/mac-run.sh --gpu slang-vk-g$i $K/mac-drv.sh timeout 3000 $T -api vk -skip-api-detection -compile-test false -hide-ignored -use-test-server -server-count 2 ${G[$i]}

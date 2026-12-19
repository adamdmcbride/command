#!/bin/bash
# MacBook: waits (up to 6 h) until ~/claude-intel-vk/latest resolves to a build matching $1 (e.g. v26), then
# reruns the Slang D + A/B cases on it, one file at a time under mac-gpu-cool.sh. Output logs/mac-slang-<build>.txt
K=$HOME/claude-khronos; P=${1:-v26}
for i in $(seq 2160); do b=$(basename $(readlink -f $HOME/claude-intel-vk/latest)); case $b in $P*) break;; esac; sleep 10; done
case $b in $P*) ;; *) echo "no $P build"; exit 1;; esac
L="tests/compute/rw-texture-simple.slang tests/glsl-intrinsic/image/imageDim.slang tests/glsl-intrinsic/image/i64imageDim.slang
 tests/glsl-intrinsic/atomic/atomicStorageBuffer.slang tests/cooperative-matrix/add.slang tests/neural/mma-helper-test-single-warp.slang
 tests/neural/basic-coopmat-vector-test.slang tests/autodiff/diff-ptr-type-custom.slang tests/spirv/byte-address-buffer-with-branch-as-bindless.slang"
timeout 3000 $K/mac-gpu-cool.sh env MACVK=$HOME/claude-intel-vk/$b $K/slang/mac-slang-crash.sh $L > $K/logs/mac-slang-$b.txt 2>&1
echo "done $b"

#!/bin/bash
# Pi: Slang's own test suite (slang-test) in two passes.
#  pass 1 (CPU, no GPU lock): compile tests and CPU-target tests, -api cpu.
#  pass 2 (GPU, locked): only tests that need a render API, -api vk -compile-test false, one locked
#  slang-test run per group of test directories (each < 20 min). Test servers keep a driver abort in one
#  test (e.g. compute/byte-address-buffer-64bit, int64 on a GPU without shaderInt64) from ending the group.
# Output: ~/claude-khronos/logs/slang/<pass>-<group>.txt; summary line per file.
set -u
K=$HOME/claude-khronos; R=$K/slang; T=$R/build/aarch64/slang/Release/bin/slang-test; O=$K/logs/slang-${KIT:-next}; mkdir -p $O
cd $R/src/slang
if [ "${PASS:-all}" != gpu ]; then
  [ -s $O/cpu-all.txt ] || nice -n15 timeout 7000 $T -api cpu -hide-ignored -server-count 3 > $O/cpu-all.txt 2>&1
fi
if [ "${PASS:-all}" != cpu ]; then
  # Groups of test-directory prefixes (one locked run each); together they cover every tests/ directory.
  G=( "tests/compute/ tests/render/ tests/pipeline/ tests/bindings/ tests/gpu-feature/ tests/functional/"
      "tests/bugs/ tests/current-bugs/"
      "tests/language-feature/"
      "tests/spirv/ tests/glsl/ tests/glsl-intrinsic/ tests/vkray/ tests/ray-tracing-2/ tests/nv-extensions/"
      "tests/autodiff/ tests/autodiff-dstdlib/ tests/neural/ tests/numerics/ tests/fp-denormal-mode/"
      "tests/hlsl-intrinsic/ tests/hlsl/ tests/cooperative-matrix/ tests/cooperative-vector/ tests/generated/"
      "tests/byte-code/ tests/collections/ tests/cpp-compiler/ tests/cpu-program/ tests/cross-compile/ tests/cuda/ tests/debuginfo/ tests/diagnostics/ tests/dispatcher/ tests/downstream-validation/ tests/downstream/ tests/experiments/ tests/fcpw/ tests/feature/ tests/front-end/ tests/generics/ tests/headers/ tests/initializer-list/ tests/interop/ tests/ir/ tests/language-server/ tests/legalization/ tests/library/ tests/literate/ tests/llvm/ tests/metal/ tests/modules/ tests/obfuscate/ tests/optimization/ tests/optix/ tests/parser/ tests/preprocessor/ tests/reflection/ tests/rewriter/ tests/serialization/ tests/slang-extension/ tests/type/ tests/wasm/ tests/wgsl/ tests/workgraphs/" )
  for i in "${!G[@]}"; do
    g=${G[$i]}; n=g$i; [ -s $O/vk-$n.txt ] && grep -qE '^[0-9]+% of tests' $O/vk-$n.txt && continue
    GPU_TIMEOUT=1100 $K/env/gpu.sh $T -api vk -compile-test false -hide-ignored -use-test-server -server-count 2 $g > $O/vk-$n.txt 2>&1
    echo "group $i rc=$? $(grep -E '^[0-9]+% of tests' $O/vk-$n.txt | tail -1)"
  done
fi

#!/bin/bash
# Compiles the GLSL compute shaders to SPIR-V (glslangValidator, Vulkan 1.1)
# and validates them with spirv-val.
#   build-shaders.sh OUT_DIR [GLSLANG_BIN_DIR]
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
out=${1:?usage: build-shaders.sh OUT_DIR [BIN_DIR]}
bin=${2:-}
gl=${bin:+$bin/}glslangValidator
val=${bin:+$bin/}spirv-val
mkdir -p "$out"
fail=0
for s in inter intra deblock; do
  if ! "$gl" -V --target-env vulkan1.1 -I"$here/shaders" -o "$out/$s.spv" "$here/shaders/$s.comp" > "$out/$s.log" 2>&1; then
    echo "FAIL compile $s"; cat "$out/$s.log"; fail=1; continue
  fi
  "$val" --target-env vulkan1.1 "$out/$s.spv" || { echo "FAIL spirv-val $s"; fail=1; }
done
echo "shaders: fail=$fail"
exit $fail

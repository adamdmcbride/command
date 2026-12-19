#!/bin/bash
# Compiles the GLSL compute shaders to SPIR-V with glslang and validates them
# with spirv-val. Two variants of each: _8 (8-bit samples, profiles 0/1) and
# _hbd (16-bit samples, profiles 2/3).
#   build-shaders.sh SHADER_SRC_DIR OUT_DIR
# Finds glslangValidator / spirv-val on PATH or in $VULKAN_SDK/bin
# (the M5 has the LunarG SDK at ~/VulkanSDK/<ver>/macOS).
set -euo pipefail
src=${1:?usage: build-shaders.sh SRC OUT}
out=${2:?usage: build-shaders.sh SRC OUT}
if ! command -v glslangValidator >/dev/null; then
  sdk=${VULKAN_SDK:-$(ls -d "$HOME"/VulkanSDK/*/macOS 2>/dev/null | tail -1)}
  export PATH="$sdk/bin:$PATH"
fi
mkdir -p "$out"
env=vulkan1.2
build() {  # name source defines...
  local name=$1 file=$2
  shift 2
  for v in 8 hbd; do
    local d=(-DVP9GPU)
    [ "$v" = hbd ] && d+=(-DHBD)
    glslangValidator -V --target-env $env "${d[@]}" "$@" -o "$out/${name}_$v.spv" "$src/$file" >/dev/null ||
      { glslangValidator -V --target-env $env "${d[@]}" "$@" -o "$out/${name}_$v.spv" "$src/$file"; exit 1; }
    spirv-val --target-env $env "$out/${name}_$v.spv"
  done
}
build inter inter.comp
build tx4 tx.comp -DTXN=4
build tx8 tx.comp -DTXN=8
build tx16 tx.comp -DTXN=16
build tx32 tx.comp -DTXN=32
build intra intra.comp
build lf lf.comp
echo "shaders ok: $(ls "$out"/*.spv | wc -l | tr -d ' ') SPIR-V files, spirv-val clean"

#!/bin/bash
# Compiles the upstream HLSL compute shaders to SPIR-V with glslang.
#   build-shaders.sh UPSTREAM_LIBAV1_DIR OUT_DIR
# Register mapping per shader comes from shaders/shader_map.txt (the D3D12 root
# signatures): t0.. -> bindings 0.., u0.. -> S.., b0.. -> S+U.. (the inline
# constants block is b(C), so it lands on S+U+C), all in descriptor set 0.
# This is the layout av1vk::Device::CreateRootSignature builds.
# Expects the patched tree from fetch.sh (patches/0003 makes the HLSL glslang-
# clean); check_spirv_bindings.py checks every binding's descriptor type and the
# MB_MODE_INFO stride.
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
up=${1:?usage: build-shaders.sh LIBAV1_DIR OUT_DIR}
out=${2:?usage: build-shaders.sh LIBAV1_DIR OUT_DIR}
tmp=$out/hlsl
mkdir -p "$out" "$tmp"
cp "$up"/dx/shaders/*.h "$up"/dx/shaders/*.hlsl "$tmp"/
fail=0
n=0
while read -r name sig S U C I; do
  case "$name" in ''|'#'*) continue ;; esac
  if ! glslangValidator -D -V -S comp -e main --target-env vulkan1.1 --hlsl-iomap --hlsl-offsets \
      --stb comp 0 --suavb comp "$S" --sub comp $((S + U)) \
      -o "$out/$name.spv" "$tmp/$name.hlsl" > "$out/$name.log" 2>&1; then
    echo "FAIL compile $name"; cat "$out/$name.log"; fail=1; continue
  fi
  spirv-val --target-env vulkan1.1 "$out/$name.spv" || { echo "FAIL spirv-val $name"; fail=1; continue; }
  python3 "$here/scripts/check_spirv_bindings.py" "$out/$name.spv" "$S" "$U" "$C" "$I" || fail=1
  n=$((n + 1))
done < "$here/shaders/shader_map.txt"
echo "shaders: $n compiled, fail=$fail"
exit $fail

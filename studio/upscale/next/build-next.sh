#!/bin/bash
# Build the SPIR-V and NIS data for the upscale-next runs (no GPU needed):
#   build-next.sh OUT_DIR
# OUT_DIR gets every .spv the specs name, nis_coef_*.rgba16f, nis_push.txt, and SPV_SHA256.
# Needs glslangValidator (and spirv-val if present) and a C++17 compiler.
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd)
shared=("$H"/../spatial.glsl "$H"/../post.glsl "$H"/../fullscreen.vert)
for shader in "${shared[@]}"; do
  [[ -f $shader && -r $shader ]] || { echo "Missing shared shader: $shader" >&2; exit 1; }
done
O=$(mkdir -p "$1" && cd "$1" && pwd)
S=$O/src; rm -rf "$S"; mkdir -p "$S"
cp "$H"/shaders/*.glsl "$H"/shaders/*.comp "${shared[@]}" "$S"/
# NIS_Scaler.h with combined samplers (upchain binds sampler2D): only the NVTEX_* macro bodies change
sed -e 's/sampler2D(x, samplerLinearClamp)/x/' -e 's/sampler2D(x, sampler)/x/g' "$H/shaders/nis/NIS_Scaler.h" > "$S/nis_scaler_combined.h"
n=$(diff "$H/shaders/nis/NIS_Scaler.h" "$S/nis_scaler_combined.h" | grep -c '^>' || true)
[ "$n" = 5 ] || { echo "BUILD_NEXT NIS_Scaler.h macro edit changed $n lines, want 5"; exit 1; }
G=(glslangValidator -V --target-env vulkan1.1 "-I$S")
o(){ "${G[@]}" "$@" >/dev/null 2>&1 || { "${G[@]}" "$@"; exit 1; }; }
cd "$S"
o -S vert fullscreen.vert -o "$O/fullscreen.vert.spv"
for st in comp frag; do
  d=; [ $st = frag ] && d=-DFRAGMENT
  o -S $st $d -DFUSED spatial.glsl -o "$O/post.$st.spv"           # the 720p post pass before every upscale
  o -S $st $d spatial.glsl -o "$O/bilinear.$st.spv"
  o -S $st $d -DCATMULL command_spatial.glsl -o "$O/catmull.$st.spv"
  o -S $st $d -DEDGE command_spatial.glsl -o "$O/edge.$st.spv"
  o -S $st $d nis_frag.glsl -o "$O/nis_px.$st.spv"                # per-pixel NIS port
  o -S $st $d -DNIS_FRAG_GATHER nis_frag.glsl -o "$O/nis_px_gather.$st.spv"
done
# the official NIS compute scaler: the VK sample's build (32 x 24 blocks, 256 threads), f32 and half,
# and 32 x 16 blocks (f32 shared memory 16,208 bytes: under the Pi's 16 KiB)
NIS="-S comp -DNIS_BLOCK_WIDTH=32 -DNIS_THREAD_GROUP_SIZE=256"
o $NIS -DNIS_BLOCK_HEIGHT=24 -DNIS_USE_HALF_PRECISION=0 nis_upchain.comp -o "$O/nis_cs.spv"
o $NIS -DNIS_BLOCK_HEIGHT=24 -DNIS_USE_HALF_PRECISION=1 nis_upchain.comp -o "$O/nis_cs_half.spv"
o $NIS -DNIS_BLOCK_HEIGHT=16 -DNIS_USE_HALF_PRECISION=0 nis_upchain.comp -o "$O/nis_cs16.spv"
# the checkerboard reconstruction prototype (checkerboard/, from claude/checkerboard-design 3ba33394b)
mkdir -p "$O/cb"
for f in checker_resolve.frag upscale_bilinear.frag fullscreen.vert; do o "$H/checkerboard/$f" -o "$O/cb/$f.spv"; done
if command -v spirv-val >/dev/null; then for f in "$O"/*.spv "$O"/cb/*.spv; do spirv-val --target-env vulkan1.1 "$f"; done; echo "spirv-val ok"; fi
# constants and coefficients from the official NIS_Config.h, 1280 x 720 -> 1920 x 1080, sharpness 0.5 (the sample's default)
${CXX:-c++} -std=c++17 -O1 -I"$H" "$H/nis_params.cpp" -o "$S/nis_params"
"$S/nis_params" 1280 720 1920 1080 0.5 "$O" > "$O/nis_push.txt"
cd "$O"; shasum -a 256 *.spv cb/*.spv *.rgba16f > SPV_SHA256 2>/dev/null || sha256sum *.spv cb/*.spv *.rgba16f > SPV_SHA256
echo "BUILD_NEXT_OK $(ls "$O"/*.spv "$O"/cb/*.spv | wc -l | tr -d ' ') spv"

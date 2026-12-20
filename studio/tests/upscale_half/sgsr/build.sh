#!/bin/bash
# Build the SGSR 1 / SGSR 2 fragment shaders f32 and half from claude/upscale-temporal's
# studio/upscale (UPSCALE dir), with this folder's mediump sgsr1.glsl for the half SGSR 1
# and sgsr1_gather.glsl (five gathers for the twelve green reads).
# The half builds: spirv-opt --convert-relaxed-to-half (mediump arithmetic -> 16-bit floats).
set -e
U=$1; O=$2; H=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$O/src-f32" "$O/src-half" "$O/src-gather" "$O/src-fetch"
cp -R "$U"/. "$O/src-f32/"; cp -R "$U"/. "$O/src-half/"; cp "$H/sgsr1.glsl" "$O/src-half/sgsr1.glsl"
cp -R "$U"/. "$O/src-gather/"; cp "$H/sgsr1_gather.glsl" "$O/src-gather/sgsr1.glsl"
cp -R "$U"/. "$O/src-fetch/"; cp "$H/sgsr1_fetch.glsl" "$O/src-fetch/sgsr1.glsl"
G="glslangValidator -V --target-env vulkan1.1 -I."
half(){ spirv-opt --convert-relaxed-to-half "$1" -o "$2"; spirv-val --target-env vulkan1.1 "$2"; }
(cd "$O/src-f32" && $G -S vert fullscreen.vert -o ../fullscreen.vert.spv >/dev/null \
  && $G -S frag -DFRAGMENT -DFUSED spatial.glsl -o ../post.frag.spv >/dev/null \
  && $G -S frag -DFRAGMENT -DSGSR1 spatial.glsl -o ../sgsr1.frag.spv >/dev/null \
  && $G -S frag -DFRAGMENT spatial.glsl -o ../bilinear.frag.spv >/dev/null \
  && $G sgsr2/sgsr2_2fs_convert.frag -o ../sgsr2_2fs_convert.spv >/dev/null \
  && $G sgsr2/sgsr2_2fs_upscale.frag -o ../sgsr2_2fs_upscale.spv >/dev/null)
(cd "$O/src-half" && $G -S frag -DFRAGMENT -DSGSR1 spatial.glsl -o ../sgsr1_mp.frag.spv >/dev/null)
(cd "$O/src-gather" && $G -S frag -DFRAGMENT -DSGSR1 spatial.glsl -o ../sgsr1_gather.frag.spv >/dev/null)
(cd "$O/src-fetch" && $G -S frag -DFRAGMENT -DSGSR1 spatial.glsl -o ../sgsr1_fetch.frag.spv >/dev/null)
half "$O/sgsr1_mp.frag.spv" "$O/sgsr1_half.frag.spv"
half "$O/sgsr2_2fs_upscale.spv" "$O/sgsr2_2fs_upscale_half.spv"
for s in sgsr1_half.frag sgsr2_2fs_upscale_half; do echo "$s f16 ops: $(spirv-dis "$O/$s.spv" | grep -c '%half')"; done
echo BUILD_OK

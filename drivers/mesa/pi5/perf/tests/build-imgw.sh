#!/bin/bash
# Build imgw for the Pi (M5 Lima guest). Generates the shader variants, compiles them with the
# private glslangValidator from the bench sysroot, then links against the Pi's libvulkan.so.1.
#   build-imgw.sh SRCDIR OUTDIR
set -eu
src=$1 out=$2; mkdir -p "$out"; g=$(mktemp -d); trap 'rm -rf "$g"' EXIT
S=/mnt/command-os/work/claude-perf/bench/sysroot
export PATH=$S/usr/bin:$PATH LD_LIBRARY_PATH=$S/usr/lib/aarch64-linux-gnu
val='vec4(fract((p.x + 0.5) * 0.00390625 + float(pc.rep) * 0.01), fract((p.y + 0.5) * 0.0078125), fract((p.x + p.y) * 0.001953125), 1.0)'
hdr=$out/imgw_spv.h; inc=$out/imgw_cases.inc; : > "$hdr"; : > "$inc"
emit(){ # name stage file
  glslangValidator -V --target-env vulkan1.1 -S "$2" --vn "$1" -o "$g/$1.h" "$3" >/dev/null; cat "$g/$1.h" >> "$hdr"; }
for fmt in rgba8:VK_FORMAT_R8G8B8A8_UNORM:4 rgba16f:VK_FORMAT_R16G16B16A16_SFLOAT:8; do
  f=${fmt%%:*}; vk=$(echo $fmt | cut -d: -f2); bpp=${fmt##*:}
  for wg in 8x8 16x16 4x4 16x1 32x1 64x1 4x16 16x4 8x2 32x2 16x8; do wx=${wg%x*}; wy=${wg#*x}
    cat > "$g/c.comp" <<G
#version 450
layout(local_size_x = $wx, local_size_y = $wy) in;
layout(set = 0, binding = 0, $f) uniform writeonly image2D img;
layout(push_constant) uniform P { uint rep; uint w; } pc;
void main() { vec2 p = vec2(gl_GlobalInvocationID.xy); if (gl_GlobalInvocationID.x < 1920u && gl_GlobalInvocationID.y < 1080u) imageStore(img, ivec2(gl_GlobalInvocationID.xy), $val); }
G
    n=comp_${wx}x${wy}_$f; emit $n comp "$g/c.comp"; [ $wg = 8x8 ] && cp "$g/c.comp" "$g/c8.comp"
    echo "{\"img-$f-$wg\", $n, sizeof($n), $wx, $wy, $vk, $bpp, 0, VK_IMAGE_TILING_OPTIMAL}," >> "$inc"
    case $wg in 8x8|16x1|64x1|4x4) echo "{\"lin-$f-$wg\", $n, sizeof($n), $wx, $wy, $vk, $bpp, 0, VK_IMAGE_TILING_LINEAR}," >> "$inc";; esac
  done
  # Workgroup sizes that are not a multiple of 16 (the old packing path) and shared memory without a
  # barrier (each invocation reads back its own slot after other work): both must give the img- hash.
  for wg in 8x3 5x5 12x12; do wx=${wg%x*}; wy=${wg#*x}
    sed "s/local_size_x = 8, local_size_y = 8/local_size_x = $wx, local_size_y = $wy/" "$g/c8.comp" > "$g/c.comp"
    n=comp_${wx}x${wy}_$f; emit $n comp "$g/c.comp"
    echo "{\"img-$f-$wg\", $n, sizeof($n), $wx, $wy, $vk, $bpp, 0, VK_IMAGE_TILING_OPTIMAL}," >> "$inc"
  done
  for wg in 8x8 16x16 4x4 8x3; do wx=${wg%x*}; wy=${wg#*x}
    cat > "$g/m.comp" <<G
#version 450
layout(local_size_x = $wx, local_size_y = $wy) in;
layout(set = 0, binding = 0, $f) uniform writeonly image2D img;
layout(push_constant) uniform P { uint rep; uint w; } pc;
shared uint sh[$((wx * wy))];
void main() {
  uvec2 g = gl_GlobalInvocationID.xy; sh[gl_LocalInvocationIndex] = g.x | (g.y << 16);
  uint k = g.x * 2654435761u; for (int i = 0; i < 24; i++) k = k * 1664525u + 1013904223u;
  memoryBarrierShared();
  uint q = sh[gl_LocalInvocationIndex]; if (k == 0x12345u) q ^= 1u;
  vec2 p = vec2(float(q & 0xffffu), float(q >> 16));
  if (g.x < 1920u && g.y < 1080u) imageStore(img, ivec2(g), $val);
}
G
    n=shm_${wx}x${wy}_$f; emit $n comp "$g/m.comp"
    echo "{\"shm-$f-$wg\", $n, sizeof($n), $wx, $wy, $vk, $bpp, 0, VK_IMAGE_TILING_OPTIMAL}," >> "$inc"
  done
  cat > "$g/f.frag" <<G
#version 450
layout(location = 0) out vec4 o;
layout(push_constant) uniform P { uint rep; uint w; } pc;
void main() { vec2 p = floor(gl_FragCoord.xy); o = $val; }
G
  emit frag_$f frag "$g/f.frag"
  echo "{\"frag-$f\", frag_$f, sizeof(frag_$f), 0, 0, $vk, $bpp, 2, VK_IMAGE_TILING_OPTIMAL}," >> "$inc"
done
for wg in 8x8 16x1 64x1 4x4; do wx=${wg%x*}; wy=${wg#*x}
  cat > "$g/s.comp" <<G
#version 450
layout(local_size_x = $wx, local_size_y = $wy) in;
layout(set = 0, binding = 0) writeonly buffer B { uint d[]; } b;
layout(push_constant) uniform P { uint rep; uint w; } pc;
void main() { vec2 p = vec2(gl_GlobalInvocationID.xy); if (gl_GlobalInvocationID.x < 1920u && gl_GlobalInvocationID.y < 1080u) b.d[gl_GlobalInvocationID.y * 1920u + gl_GlobalInvocationID.x] = packUnorm4x8($val); }
G
  n=ssbo_${wx}x${wy}; emit $n comp "$g/s.comp"
  echo "{\"ssbo-rgba8-$wg\", $n, sizeof($n), $wx, $wy, VK_FORMAT_R8G8B8A8_UNORM, 4, 1, VK_IMAGE_TILING_OPTIMAL}," >> "$inc"
done
cat > "$g/v.vert" <<G
#version 450
void main() { vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2); gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }
G
emit vert vert "$g/v.vert"
g++ -std=c++17 -O2 -Wall -Wextra -Wno-missing-field-initializers -I"$S/usr/include" -I"$out" "$src/imgw.cpp" -o "$out/imgw" -L"$S/usr/lib/aarch64-linux-gnu" -lvulkan
echo "BUILT $out/imgw $(sha256sum < "$out/imgw" | cut -c1-16) cases=$(wc -l < "$inc")"

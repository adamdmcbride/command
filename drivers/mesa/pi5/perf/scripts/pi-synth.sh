#!/bin/bash
# Pi: GPU-bound glmark2-es2 (X11, off-screen FBO) and vkmark (headless) scenes at 1920x1080 on one or
# more Mesa prefixes, interleaved A B A B for ROUNDS rounds, inside ONE GPU-lock hold.
#   pi-synth.sh OUT ROUNDS NAME=PREFIX [NAME=PREFIX ...]
# Run as: flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 pi-synth.sh ...
set -u
B=$HOME/claude-perf/bench; out=$1; n=$2; shift 2; mkdir -p "$out/home"; out=$(cd "$out" && pwd)
here=$(dirname "$(readlink -f "$0")")
KR=/usr/local/bin/command-kde-run   # glmark2 is off-screen; DISPLAY comes from command-kde-run, never KDE's /proc
DUR=${DUR:-5}
GL="texture shading:shading=phong bump:bump-render=normals effect2d pulsar desktop refract terrain jellyfish shadow ideas"
VK="vertex texture shading cube clear effect2d desktop"
temp(){ echo $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 )); }
gs(){ awk 'NR>1{printf "%s=%s ", $1, $4}' /sys/class/drm/card*/device/gpu_stats; awk 'NR==2{print "ts="$2}' /sys/class/drm/card*/device/gpu_stats; }
for ((r = 1; r <= n; r++)); do
  list=("$@"); (( r % 2 == 0 )) && { rev=(); for ((i=${#list[@]}-1;i>=0;i--)); do rev+=("${list[i]}"); done; list=("${rev[@]}"); }
  for nv in "${list[@]}"; do name=${nv%%=*}; P=$(cd "${nv#*=}" && pwd); lib=$P/lib; d=$out/$name-r$r; mkdir -p "$d" "$d/rt"; chmod 700 "$d/rt"
    echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$lib/libEGL_mesa.so.0\"}}" > "$d/egl.json"
    echo "{\"file_format_version\":\"1.0.1\",\"ICD\":{\"api_version\":\"1.3.370\",\"library_arch\":\"64\",\"library_path\":\"$lib/libvulkan_broadcom.so\"}}" > "$d/vk.json"
    gla=(); for s in $GL; do gla+=(-b "$s:duration=$DUR"); done
    vka=(); for s in $VK; do vka+=(-b "$s:duration=$DUR"); done
    g0=$(gs); t0=$(temp)
    "$KR" --wait env HOME=$out/home XDG_RUNTIME_DIR="$d/rt" LD_LIBRARY_PATH="$lib" __EGL_VENDOR_LIBRARY_FILENAMES="$d/egl.json" \
      python3 -I "$here/rusage.py" "$d/glmark2.log" "$B/glmark2/bin/glmark2-es2" --off-screen --size 1920x1080 "${gla[@]}" > "$d/glmark2.rusage"
    g1=$(gs); t1=$(temp)
    env HOME=$out/home VK_DRIVER_FILES="$d/vk.json" \
      python3 -I "$here/rusage.py" "$d/vkmark.log" "$B/vkmark/bin/vkmark" --winsys headless --size 1920x1080 "${vka[@]}" > "$d/vkmark.rusage"
    g2=$(gs); t2=$(temp)
    gl=$(grep -oE '^\[[a-z0-9]+\].*FPS: [0-9]+' "$d/glmark2.log" | sed -E 's/^\[([a-z0-9]+)\].*FPS: ([0-9]+)/\1=\2/' | tr '\n' ' ')
    vk=$(grep -oE '^\[[a-z0-9]+\].*FPS: [0-9]+' "$d/vkmark.log" | sed -E 's/^\[([a-z0-9]+)\].*FPS: ([0-9]+)/\1=\2/' | tr '\n' ' ')
    echo "SYNTH $name r$r glmark2 score=$(grep -o 'Score: [0-9]*' "$d/glmark2.log" | cut -c8-) $gl | $(cat "$d/glmark2.rusage") | $(python3 -I "$here/gpubusy.py" "$g0" "$g1") | temp=${t0}-${t1}C"
    echo "SYNTH $name r$r vkmark score=$(grep -o 'Score: [0-9]*' "$d/vkmark.log" | cut -c8-) $vk | $(cat "$d/vkmark.rusage") | $(python3 -I "$here/gpubusy.py" "$g1" "$g2") | temp=${t1}-${t2}C"
  done
done | tee "$out/synth.txt"

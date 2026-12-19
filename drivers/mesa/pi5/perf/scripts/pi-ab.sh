#!/bin/bash
# Pi 5: interleaved game benchmark rounds inside ONE GPU-lock hold (quiet GPU for the whole comparison).
#   pi-ab.sh OUT ROUNDS NAME=PREFIX [NAME=PREFIX ...]    runs A B A B ... (odd rounds reversed)
# Run as: flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 pi-ab.sh ...
set -u
here=$(dirname "$(readlink -f "$0")"); out=$1; n=$2; shift 2; mkdir -p "$out"
for ((r = 1; r <= n; r++)); do
  list=("$@"); (( r % 2 == 0 )) && { rev=(); for ((i=${#list[@]}-1;i>=0;i--)); do rev+=("${list[i]}"); done; list=("${rev[@]}"); }
  for nv in "${list[@]}"; do name=${nv%%=*}; pre=${nv#*=}
    "$here/pi-game.sh" "$pre" "$out" "$name-r$r" > "$out/$name-r$r.txt" 2>&1
    echo "AB $name r$r $(grep -o 'median_ms=[0-9.]* p95_ms=[0-9.]* p99_ms=[0-9.]*' "$out/$name-r$r/summary.txt" | head -1) $(grep -o 'render_gpu_ms=[0-9.]*\|hash=[0-9a-f]*' "$out/$name-r$r/summary.txt" | head -2 | tr '\n' ' ') $(grep -o 'user_s=[0-9.]* sys_s=[0-9.]*' "$out/$name-r$r/summary.txt") $(grep gpu_busy_pct "$out/$name-r$r/summary.txt" | cut -c14-) $(grep -o 'temp=[0-9]*C' "$out/$name-r$r/summary.txt" | tr '\n' ' ')"
    grep -q 'median_ms=' "$out/$name-r$r/summary.txt" || { echo "AB_STOP $name r$r gave no frame times"; exit 3; }
  done
done | tee "$out/ab.txt"

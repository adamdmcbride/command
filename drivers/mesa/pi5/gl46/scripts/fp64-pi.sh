#!/usr/bin/env bash
# Pi: fp64 builtin values and times for one kit (probe fp64time, every case), headless EGL.
#   fp64-pi.sh KIT OUT     Run as: flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD fp64-pi.sh KIT OUT
set -u
kit=$(cd "$1" && pwd); out=$2; mkdir -p "$out"; out=$(cd "$out" && pwd)
if pgrep -x deqp-vk >/dev/null || pgrep -x glcts >/dev/null; then echo "PI_BUSY"; exit 8; fi
cat >"$out/egl.json" <<J
{"file_format_version":"1.0.0","ICD":{"library_path":"$kit/libEGL_mesa.so.0"}}
J
export HOME="$out/home"; mkdir -p "$HOME"
export __EGL_VENDOR_LIBRARY_FILENAMES="$out/egl.json" LD_LIBRARY_PATH="$kit" MESA_SHADER_CACHE_DISABLE=true
echo "start $(date -u +%T) temp $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C fan $(cat /sys/class/thermal/cooling_device0/cur_state 2>/dev/null)/$(cat /sys/class/thermal/cooling_device0/max_state 2>/dev/null)" > "$out/summary.txt"
( ulimit -c 0; timeout 900 "$kit/probe" fp64time ) > "$out/fp64.out" 2> "$out/fp64.err"; echo "rc=$?" >> "$out/fp64.out"
grep -h "^TIME\|^CHECK\|^END\|^rc=" "$out/fp64.out" >> "$out/summary.txt"
echo "end $(date -u +%T) temp $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C" >> "$out/summary.txt"

#!/usr/bin/env bash
# Pi: astcve CASES on one kit, headless EGL. Run under: flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD run-ve.sh KIT CASES OUT
set -u
kit=$(cd "$1" && pwd); cases=$(cd "$(dirname "$2")" && pwd)/$(basename "$2"); out=$3; mkdir -p "$out"; out=$(cd "$out" && pwd)
if pgrep -x deqp-vk >/dev/null || pgrep -x glcts >/dev/null; then echo PI_BUSY; exit 8; fi
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > "$out/egl.json"
export HOME="$out/home"; mkdir -p "$HOME"
export __EGL_VENDOR_LIBRARY_FILENAMES="$out/egl.json" LD_LIBRARY_PATH="$kit" MESA_SHADER_CACHE_DISABLE=true
echo "fan $(cat /sys/class/thermal/cooling_device0/cur_state)/$(cat /sys/class/thermal/cooling_device0/max_state) temp $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C" > "$out/ve.out"
timeout 300 "$(dirname "$0")/astcve-u8" "$cases" >> "$out/ve.out" 2> "$out/ve.err"; echo "rc=$?" >> "$out/ve.out"

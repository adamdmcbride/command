#!/usr/bin/env bash
# Pi: the gl46 pixel probe (all default tests, or the named ones) on one private kit, headless
# EGL. No fan handling here: run it as
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD probe-pi.sh KIT OUT [tests...]
set -u
kit=$(cd "$1" && pwd); out=$2; shift 2; mkdir -p "$out"; out=$(cd "$out" && pwd)
if pgrep -x deqp-vk >/dev/null || pgrep -x glcts >/dev/null; then echo PI_BUSY; exit 8; fi
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > "$out/egl.json"
export HOME="$out/home"; mkdir -p "$HOME"
export __EGL_VENDOR_LIBRARY_FILENAMES="$out/egl.json" LD_LIBRARY_PATH="$kit" MESA_SHADER_CACHE_DISABLE=true
t0="start $(date -u +%T) temp $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C fan $(cat /sys/class/thermal/cooling_device0/cur_state)/$(cat /sys/class/thermal/cooling_device0/max_state)"
( ulimit -c 0; timeout 600 "$kit/probe" "$@" ) > "$out/probe.out" 2> "$out/probe.err"; echo "rc=$?" >> "$out/probe.out"
{ echo "$t0"; grep -h "^CHECK\|^END\|^rc=" "$out/probe.out"; echo "end $(date -u +%T) temp $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"; } > "$out/summary.txt"

#!/usr/bin/env bash
# Pi: run the gl46 pixel probe (tests/probe.c) and probe16k against one private kit, headless
# EGL surfaceless. Nothing is installed; the kit is reached through the glvnd vendor file.
#   pi-probe.sh KIT OUT [probe test names...]   (ONLY16K=1: probe16k alone)
# Run it as: flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD pi-probe.sh ...
# Run under command-fan-max -- (no fan writes here). Each program has a 300 s limit.
set -euo pipefail
kit=$(cd "$1" && pwd); out=$2; shift 2
mkdir -p "$out"; out=$(cd "$out" && pwd)
if pgrep -a deqp || pgrep -a glcts; then echo "another CTS run is active; not starting"; exit 2; fi
# Fan: the caller wraps this script: flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD <script> ...
# (owner rule: fan on auto, max only while testing; the script never sets the fan itself).
zone=/sys/class/thermal/thermal_zone0
cat >"$out/egl.json" <<J
{"file_format_version":"1.0.0","ICD":{"library_path":"$kit/libEGL_mesa.so.0"}}
J
export HOME="$out/home"; mkdir -p "$HOME"
export __EGL_VENDOR_LIBRARY_FILENAMES="$out/egl.json" LD_LIBRARY_PATH="$kit" MESA_SHADER_CACHE_DISABLE=true
run(){ local name=$1; shift; echo "$(date -u +%T) $name temp $(( $(cat $zone/temp) / 1000 ))C"
  timeout 300 "$@" >"$out/$name.out" 2>"$out/$name.err" || echo "rc=$?" >>"$out/$name.out"; tail -1 "$out/$name.out"; }
if [ -n "${ONLY16K:-}" ]; then :; elif [ $# -eq 0 ]; then run probe "$kit/probe"; else for t in "$@"; do run "probe-$t" "$kit/probe" "$t"; done; fi
[ -x "$kit/probe16k" ] && run probe16k env V3D_PROBE_NATIVE_16K=1 "$kit/probe16k" ${PROBE16K_CASES:-}
grep -h '^FAIL\|^END\|rc=' "$out"/*.out | sort | uniq -c

#!/bin/bash
# Pi: runs one command against a private rusticl kit (nothing installed). Wrap the call in
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD pi-run.sh ...
#   pi-run.sh KIT OUTDIR TIMEOUT cmd args...     (cwd: the command's own directory if it is a CTS test)
set -u
kit=$(cd "$1" && pwd); out=$2; tmo=$3; shift 3
mkdir -p "$out/icd" "$out/home"; out=$(cd "$out" && pwd)
echo "$kit/libRusticlOpenCL.so.1" > "$out/icd/rusticl.icd"
export OCL_ICD_VENDORS=$out/icd LD_LIBRARY_PATH=$kit HOME=$out/home XDG_CACHE_HOME=$out/home/cache
# kits made with EGLKIT=1 carry the lane's EGL/GL stack (GL interop probes)
[ -e "$kit/50_mesa.json" ] && export __EGL_VENDOR_LIBRARY_FILENAMES=$kit/50_mesa.json
case "$1" in */*) cd "$(dirname "$1")"; set -- "./$(basename "$1")" "${@:2}";; esac
timeout "$tmo" "$@"

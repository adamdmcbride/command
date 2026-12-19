#!/bin/bash
# conf-glcts.sh KITGL OUTDIR NAME LIST ARGS... — one hold's worth of a glcts caselist (inside gpu.sh).
# Resumes from earlier parts (qpa-rest.py); each deqp process gets the remaining cases; a crash ends a process
# and the next one starts after the crashed case. glcts is the surfaceless-EGL build (pbuffer/fbo surfaces).
set -u; K=$1; O=$2; n=$3; lst=$4; shift 4; R=$(cd "$(dirname "$0")" && pwd)
CT=$HOME/claude-intel-gl/glcts
export LD_LIBRARY_PATH=$K/lib LIBGL_DRIVERS_PATH=$K/lib/dri GBM_BACKENDS_PATH=$K/lib/gbm \
  __EGL_VENDOR_LIBRARY_FILENAMES=$K/share/glvnd/egl_vendor.d/50_mesa.json __GLX_VENDOR_LIBRARY_NAME=mesa \
  EGL_PLATFORM=surfaceless HOME=$O/home XDG_CACHE_HOME=$O/cache MESA_SHADER_CACHE_DIR=$O/cache
mkdir -p "$HOME" "$O/cache"; cd "$CT"
for k in $(seq 1 200); do
  left=$(python3 -I "$R/qpa-rest.py" "$lst" "$O/$n.rest" "$O/$n.sum" "$O"/$n.*.qpa)
  [ "$left" = 0 ] && { echo "GLCTS_DONE $n"; exit 0; }
  # a process that records no result at all (e.g. a FATAL ERROR in test-group init) would restart on the same case
  # forever: if the last part made no progress, record its first case as Fatal and skip it
  if [ -n "${prev:-}" ] && [ "$left" = "$prev" ]; then
    printf 'Fatal\t%s\t%s\n' "$(head -1 "$O/$n.rest")" "$(grep -m1 'FATAL ERROR' "$O/$n.$part.out" 2>/dev/null | cut -c1-120)" >> "$O/$n.skip"
    left=$(python3 -I "$R/qpa-rest.py" "$lst" "$O/$n.rest" "$O/$n.sum" "$O"/$n.*.qpa); [ "$left" = 0 ] && { echo "GLCTS_DONE $n"; exit 0; }
  fi; prev=$left
  part=$(ls "$O"/$n.*.qpa 2>/dev/null | wc -l)
  ./glcts --deqp-caselist-file="$O/$n.rest" --deqp-log-images=disable --deqp-log-shader-sources=disable \
    --deqp-log-filename="$O/$n.$part.qpa" --deqp-archive-dir="$CT" "$@" > "$O/$n.$part.out" 2>&1
done
echo "GLCTS_MORE $n"; exit 3

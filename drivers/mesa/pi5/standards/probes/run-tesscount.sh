#!/bin/bash
# Pi (real GPU) or M5 guest (noop shim, SHIM=path): runs tesscount over all variants against a GL kit.
#   run-tesscount.sh KITDIR BIN
set -u; kit=$(cd "$1" && pwd); bin=$2
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > "$kit/egl-probe.json"
for v in const uniform ubo attr; do for m in triangles quads isolines; do for p in fill point; do for x in noxfb xfb; do
  timeout 20 env MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES="$kit/egl-probe.json" LD_LIBRARY_PATH="$kit:${EXTRA_LIBS:-}" ${SHIM:+LD_PRELOAD=$SHIM} \
    "$bin" $v $m $p $x 2>&1 | grep -E "RESULT|CHECK|COMPILE|LINK" || echo "NORESULT $v $m $p $x rc=$?"
done; done; done; done

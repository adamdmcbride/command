#!/usr/bin/env bash
# Guest: run mixprobe against a built kit under the noop DRM shim. run.sh KITDIR OUT
set -u; kit=$1; out=$2; mkdir -p "$out"; o=/mnt/command-os/work/gl27-1216.6Rx9HcBx
inc=$o/deps/usr/include; lib=$o/deps/usr/lib/aarch64-linux-gnu; here=$(dirname "$0")
g++ -std=c++17 -O1 -I"$inc" "$here/mixprobe.cpp" -L"$lib" -Wl,-rpath-link,"$lib" -lGL -lEGL -o "$out/mixprobe" || exit 1
mkdir -p "$out/k"; cp -a "$kit"/lib* "$out/k/"; ln -sf libEGL_mesa.so.0.0.0 "$out/k/libEGL_mesa.so.0"; ln -sf libgbm.so.1.0.0 "$out/k/libgbm.so.1"
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$out/k/libEGL_mesa.so.0\"}}" > "$out/vendor.json"
for t in double dvec2 dvec4; do for s in same bool; do
  sel=$t; [ $s = bool ] && { [ $t = double ] && sel=bool || sel=bvec${t#dvec}; }
  timeout 60 env MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES="$out/vendor.json" LD_PRELOAD="$o/work/libv3d_noop_drm_shim.so" LD_LIBRARY_PATH="$out/k:$lib:$o/sdk/usr/lib/aarch64-linux-gnu" "$out/mixprobe" $t $sel >"$out/$t-$sel.out" 2>"$out/$t-$sel.err"; rc=$?
  echo "$t $sel rc=$rc $(grep -a -m1 "Unknown NIR\|MIXPROBE\|CHECK\|COMPILE" "$out/$t-$sel.out" "$out/$t-$sel.err" | cut -d: -f2- | cut -c1-120)"
done; done

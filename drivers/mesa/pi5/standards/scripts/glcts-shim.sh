#!/bin/bash
# M5 guest: runs ES CTS cases (surfaceless glcts from build-glcts.sh) one by one under Codex's
# V3D no-device shim with a GL kit, recording each case's status and route trace lines.
# Pixels and buffer contents are meaningless without a GPU: use this to see which cases the
# driver refuses (STAGETRACE/PATCHTRACE/EVALTRACE/CTRLTRACE) and where it crashes or hangs.
#   glcts-shim.sh KITDIR LIST OUT [per-case seconds]
set -u
R=/mnt/command-os/work/claude-standards; o=/mnt/command-os/work/gl27-1216.6Rx9HcBx; L=$o/deps/usr/lib/aarch64-linux-gnu
K=$1; list=$2; out=$3; secs=${4:-60}; mkdir -p $out; G=$R/glcts-build/external/openglcts/modules
t=$(mktemp -d /tmp/cstd-gc-XXXX); trap "rm -rf $t" EXIT
ln -s $K/libEGL_mesa.so.0.0.0 $t/libEGL_mesa.so.0; ln -s $K/libgallium-27.0.0-devel.so $t/; ln -s $K/libgbm.so.1.0.0 $t/libgbm.so.1; ln -s $o/work/libexpat.so.1.11.2 $t/libexpat.so.1
printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/libEGL_mesa.so.0"}}\n' $t > $t/egl.json
: > $out/summary.tsv
while read -r c; do [ -n "$c" ] || continue
  s=$(date +%s%N)
  (cd $G && timeout $secs env HOME=$t __EGL_VENDOR_LIBRARY_FILENAMES=$t/egl.json LD_LIBRARY_PATH=$t:$L:$o/sdk/usr/lib/aarch64-linux-gnu \
    LD_PRELOAD=$o/work/libv3d_noop_drm_shim.so EGL_PLATFORM=surfaceless MESA_SHADER_CACHE_DISABLE=true V3D_PATCH_TRACE=1 ${TC_ENV:-} \
    ./glcts --deqp-case="$c" --deqp-log-filename=$t/x.qpa --deqp-log-images=disable --deqp-log-shader-sources=disable \
    --deqp-surface-type=pbuffer --deqp-surface-width=256 --deqp-surface-height=256 > $t/o.txt 2>&1); rc=$?
  e=$(( ($(date +%s%N) - s) / 1000000 ))
  st=$(grep -o 'StatusCode="[A-Za-z]*"' $t/x.qpa 2>/dev/null | head -1 | cut -d'"' -f2); st=${st:-rc$rc}
  tr=$(grep -hoE "^(STAGETRACE|EVALTRACE|CTRLTRACE)[^ ]* [^ ]+" $t/o.txt | sort | uniq -c | tr -s ' ' | tr '\n' ';')
  pt=$(grep -c "^PATCHTRACE" $t/o.txt)
  printf '%s\t%s\t%sms\t%s\t%s\n' "$c" "$st" "$e" "patch=$pt" "$tr" >> $out/summary.tsv
  n=$((${n:-0}+1)); cp $t/o.txt $out/$n.log; rm -f $t/x.qpa
done < $list
cut -f2 $out/summary.tsv | sort | uniq -c

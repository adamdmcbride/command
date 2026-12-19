#!/bin/bash
# Pi: the standards lane's p030gl2 probe (4K P030 SAND128 decoder frame, one EGLImage, samplerExternalOES),
# copied read-only into tests/, run on several GL drivers with DRAWS=1,2,4 in one lock hold.
#   pi-p030.sh OUT NAME=KIT|PREFIX ...      (kit: libEGL_mesa/libgallium/libgbm; prefix: .../lib)
set -u
here=$(dirname "$(readlink -f "$0")"); out=$1; shift; mkdir -p "$out"
S=$HOME/claude-standards; K=$S/kit-va; F=${P030FILE:-$S/va-out/test-3840x2160-main10-60-120.mkv}
gs(){ cat /sys/class/drm/card*/device/gpu_stats 2>/dev/null | awk 'NR>1{printf "%s=%s ", $1, $3}'; }
for nv in "$@"; do n=${nv%%=*}; k=$(cd "${nv#*=}" && pwd); [ -e "$k/libgallium-27.0.0-devel.so" ] || k=$k/lib
  t=$(mktemp -d /tmp/cperf-p030-XXXX)
  ln -s $k/libEGL_mesa.so.0* $t/ 2>/dev/null; ln -sf $k/libEGL_mesa.so.0.0.0 $t/libEGL_mesa.so.0 2>/dev/null || ln -sf $k/libEGL_mesa.so.0 $t/libEGL_mesa.so.0
  ln -s $k/libgallium-27.0.0-devel.so $t/; ln -sf $k/libgbm.so.1* $t/ 2>/dev/null
  printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/libEGL_mesa.so.0"}}\n' $t > $t/egl.json
  for dr in ${P030DRAWS:-1 2 4}; do
    a=$(gs); r=$(timeout 120 env HOME=$t MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$t/egl.json \
      LD_LIBRARY_PATH=$t:$K LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request DRAWS=$dr ${P030ENV:-} "$here/p030gl2" $F ${P030ARGS:-30 60} 2>&1 | grep -E "^(GL|TIME|FIT|CENTRE|RESULT)${P030KEEP:+|$P030KEEP}" )
    echo "$r" > "$out/$n-d$dr.txt"
    echo "P030 $n draws=$dr $(echo "$r" | grep -o 'V3D [0-9.]* ms per frame') | $(echo "$r" | grep '^GL' | grep -o 'git-[0-9a-f]*') | fit=$(echo "$r" | grep '^FIT\|^CENTRE' | sha256sum | cut -c1-12) $(echo "$r" | grep CENTRE) temp=$(( $(cat /sys/class/thermal/thermal_zone0/temp)/1000 ))C"
  done; rm -rf $t
done | tee "$out/summary.txt"

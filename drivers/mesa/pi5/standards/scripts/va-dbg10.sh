#!/bin/bash
# Pi (caller holds the GPU lock): why 4K Main10 vaGetImage stops after ~10 frames (CPU detile, then TFU).
P=$HOME/claude-standards; O=$P/va-out; K=$P/kit-va4; src=$O/test-3840x2160-main10-60-120.mkv
for E in V4L2R_SAND_CPU=1 V4L2R_X=0; do echo "=== $E CMA_FREE_KB $(awk "/CmaFree/{print \$2}" /proc/meminfo)"
  env $E HOME=$P/home LIBVA_MESSAGING_LEVEL=2 LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K \
    timeout 60 ffmpeg -y -nostdin -hide_banner -loglevel verbose -hwaccel vaapi -hwaccel_device /dev/dri/renderD128 -hwaccel_output_format vaapi \
    -i $src -frames:v 30 -vf "hwdownload,format=p010le" -f null - 2>&1 | grep -iv "^\s*$\|frame=\|Stream mapping\|Input #\|Output #\|Metadata\|Duration\|encoder\|Side data" | tail -25
  echo "CMA_FREE_KB after $(awk "/CmaFree/{print \$2}" /proc/meminfo)"
done
# P030 one-EGLImage: per-import vs per-draw V3D cost (DRAWS 1/2/4), system driver, BT.2020 hint; then bilinear vs nearest colour fit.
F=$O/test-3840x2160-main10-60-120.mkv; VA="LIBVA_DRIVERS_PATH=$P/kit-va/dri LIBVA_DRIVER_NAME=v4l2_request"
for d in 1 2 4; do echo "=== p030gl2 system HINT=2020 DRAWS=$d"; t=$(mktemp -d /tmp/cstd-p030-XXXX)
  timeout 120 env HOME=$t MESA_SHADER_CACHE_DISABLE=true HINT=2020 DRAWS=$d $VA LD_LIBRARY_PATH=$P/kit-va $P/bin/p030gl2 $F 30 40 2>&1 | grep -v "^libva\|^\[hevc\|^FIT BT.601\|^FIT BT.709"; rm -rf $t; done
echo "=== p030gl2 system HINT=2020 NEAREST"; t=$(mktemp -d /tmp/cstd-p030-XXXX)
timeout 120 env HOME=$t MESA_SHADER_CACHE_DISABLE=true HINT=2020 NEAREST=1 $VA LD_LIBRARY_PATH=$P/kit-va $P/bin/p030gl2 $F 30 8 2>&1 | grep "^FIT BT.2020\|^WORST\|^RESULT"; rm -rf $t

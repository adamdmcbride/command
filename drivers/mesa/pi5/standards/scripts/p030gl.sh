#!/bin/bash
# Pi (caller holds the GPU lock): P030 SAND128 as one EGLImage, samplerExternalOES; system driver and kit-f11.
P=$HOME/claude-standards; K=$P/kit-va; F=$P/va-out/test-3840x2160-main10-60-120.mkv
VA="LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request"
for h in default 709 2020; do
  echo "=== system driver HINT=$h"; t=$(mktemp -d /tmp/cstd-p030-XXXX)
  timeout 120 env HOME=$t MESA_SHADER_CACHE_DISABLE=true HINT=$h $VA LD_LIBRARY_PATH=$K $P/bin/p030gl $F 30 60 2>&1 | grep -v "^libva\|^\[hevc"; echo "rc=$?"; rm -rf $t
done
for h in default; do
  echo "=== kit-f11 HINT=$h"
  BOXT=120 PENV="HINT=$h $VA" $P/one-probe.sh $P/kit-f11 p030gl $F 30 60 2>&1 | grep -v "^libva\|^\[hevc"; echo "rc=$?"
done

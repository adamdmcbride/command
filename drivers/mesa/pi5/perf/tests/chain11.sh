#!/bin/bash
# Pi chain 11: kwin regression hunt. 4K 8-bit HEVC (NV12 SAND128 decoder frames) imported as one EGLImage and drawn
# full screen, V3D ms per frame, on prefix-next (the driver kwin uses since 00:33) and the older system builds.
P=$HOME/claude-perf
export P030FILE=$HOME/claude-standards/va-out/test-3840x2160-main-60-120.mkv P030DRAWS="1 2" P030ARGS="30 60"
$P/tests/pi-p030.sh ${RUN:-$P/chain11} sys=/opt/command-os/mesa-command usr=/usr m27=/opt/command-os/mesa27 m27o=/opt/command-os/mesa27-original-6764cae9 d4b=$P/d4b/kit

#!/bin/bash
# Pi chain 6: dEQP-EGL image groups on sys and d4b (0001-0003).
P=$HOME/claude-perf
$P/tests/pi-cts-egl.sh $P/lists/egl-image.txt $P/chain6 sys=/opt/command-os/mesa-command d4b=$P/d4b/kit

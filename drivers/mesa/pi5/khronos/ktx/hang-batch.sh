#!/bin/bash
# Pi, one GPU job: reruns one original KTX GPU part exactly as at 19:57 (xargs, one ktxvk process for all files)
# and stamps every output line with the time and the V3D hang-reset count, so a reset can be tied to a file.
# Usage: hang-batch.sh <part list> [bin]
L=$1; BIN=${2:-$HOME/claude-khronos/ktx/ktxvk}
c() { dmesg 2>/dev/null | grep -c "Resetting GPU for hang"; }
echo "KIT ${KHR_KIT:-?} BIN $BIN start resets=$(c) $(date +%T)"
xargs -a $L $BIN 2>&1 | while IFS= read -r l; do echo "$(date +%T.%N | cut -c1-12) r=$(c) ${l:0:180}"; done
echo "END resets=$(c) $(date +%T)"

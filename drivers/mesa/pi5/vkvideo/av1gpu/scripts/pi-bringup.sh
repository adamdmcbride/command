#!/bin/bash
# Pi, first V3D runs (through pi-locked-show.sh, one locked run):
#   1. av1gpu_idct_test on a few blocks per transform (smallest dispatches),
#   2. one frame of t64 with one submit per dispatch (names logged),
#   3. the small clips, 60 s each.
# Stops at the first failure, timeout or GPU reset.
source "$(dirname "$0")/pi-env.sh"
run=$1
mkdir -p "$run"
exec > >(tee -a "$run/log") 2>&1
r0=$(resets)
echo "bring-up $(date +%FT%T) resets=$r0 temp=$(temp_c)C fan=$(cat /sys/class/thermal/cooling_device0/cur_state 2>/dev/null)/$(cat /sys/class/thermal/cooling_device0/max_state 2>/dev/null)"
stop() { echo "DONE status=$1 resets=$(resets) temp=$(temp_c)C"; sleep 8; exit "$1"; }
echo "== idct unit test (4 blocks per case)"
kit 60 "$D/av1gpu_idct_test" --spv "$D/spv" --blocks 4 > "$run/idct.out" 2>&1; rc=$?
grep -v " done$" "$run/idct.out" | tail -8
[ "$(resets)" -gt "$r0" ] && { echo "!!! GPU reset"; stop 3; }
[ $rc -ne 0 ] && stop 1
echo "== idct unit test (64 blocks per case, large coefficients)"
kit 60 "$D/av1gpu_idct_test" --spv "$D/spv" --blocks 64 --amp 30000 2000 > "$run/idct2.out" 2>&1; rc=$?
grep -v " done$" "$run/idct2.out" | tail -4
[ "$(resets)" -gt "$r0" ] && { echo "!!! GPU reset"; stop 3; }
[ $rc -ne 0 ] && stop 1
NO_SLEEP=1 bash "$(dirname "$0")/pi-check.sh" "$run/first" --first --clip-timeout 60 "$D/clips/t64.ivf" | grep -v "^av1vk: dispatch" ; rc=${PIPESTATUS[0]}
tail -2 "$run/first/t64.err"
[ $rc -ne 0 ] && stop $rc
NO_SLEEP=1 bash "$(dirname "$0")/pi-check.sh" "$run/small" --clip-timeout 60 \
  "$D"/clips/{t64,t144,t144s,t144p10,t480,t480a,fg1,fg10,fg1p10,sr,srp10,sb128,sb128p10}.ivf; rc=$?
stop $rc

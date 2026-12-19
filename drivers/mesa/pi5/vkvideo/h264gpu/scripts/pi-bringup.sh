#!/bin/bash
# Pi, first V3D runs of h264gpu. NOT RUN YET: start it only when the
# coordinator says the GPU is free, through the shared lock:
#   bash ~/claude-vkvideo/h264gpu/src/scripts/pi-locked-show.sh 1800 \
#        ~/claude-vkvideo/h264gpu/src/scripts/pi-bringup.sh ~/claude-vkvideo/h264gpu/runs/bringup1
# Steps (each stops at the first mismatch, crash, timeout or GPU reset):
#   1. one picture of an intra-only clip without deblocking, one picture in
#      flight (intra wavefronts only);
#   2. the same clip whole, then with deblocking (deblock wavefronts);
#   3. P and B clips at 176x144 (inter, weighted prediction, direct);
#   4. the 480p and 1080p clips with --timing; 2160p last (largest buffers);
#   5. the ITU conformance streams that were bit-exact on lavapipe.
source "$(dirname "$0")/pi-env.sh"
run=${1:?usage: pi-bringup.sh RUN_DIR}
S=$(dirname "$0")
mkdir -p "$run"
exec > >(tee -a "$run/log") 2>&1
r0=$(resets)
echo "h264gpu bring-up $(date +%FT%T) resets=$r0 temp=$(temp_c)C fan=$(fan)"
stop() { echo "DONE status=$1 resets=$(resets) temp=$(temp_c)C"; sleep 8; exit "$1"; }
step() {  # step NAME pi-check-args...
  local n=$1; shift
  bash "$S/pi-check.sh" "$run/$n" "$@"; local rc=$?
  [ "$(resets)" -gt "$r0" ] && { echo "!!! GPU reset in step $n"; stop 3; }
  [ $rc -ne 0 ] && { echo "step $n failed rc=$rc"; stop $rc; }
}
step 1-first --first --clip-timeout 60 i144_nodb
step 2-intra --clip-timeout 60 i144_nodb i144
step 3-inter --clip-timeout 120 bl144 bl144_ci bl144_sl4 main144 main144_nodb main144_tdir \
  high144 high144_cavlc high144_no8x8 high144_sl3 high144_ref4
step 4-large --clip-timeout 300 main480 high480_db high1080 high1080_sl8 high2160
if [ -s "$D/conf/pass.txt" ]; then
  step 5-itu --clip-timeout 300 $(cat "$D/conf/pass.txt")
fi
stop 0

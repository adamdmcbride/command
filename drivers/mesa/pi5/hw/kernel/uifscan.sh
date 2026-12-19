#!/bin/bash
# HVS6 UIF scanout test (hw lane LOG E15/E17), automatic: one verdict line, nobody watching.
# Run by the Pi session in a short KDE-off window (it owns the desktop and root):
#   - kernel r27 (or later, with 0001-vc4-hvs6-uif-scanout-r26.patch) booted;
#   - no compositor holds the display, so uifscan can be DRM master;
#   - as root:  sudo /home/steamos/claude-hw/kernel/uifscan.sh
# For each Pointer Word 2 reading 0..3 it composes the V3D-rendered UIF test card on a free CRTC
# into a writeback connector and compares every pixel of the linear result with the card. The HDMI
# output is not modeset (it shows the last frame). Under 3 min after the GPU lock (waits up to
# LOCKWAIT=120 s for it). Writes runs/uifscan.log.
# Verdict line: UIFSCAN VERDICT mode=<n> (the reading that matches) | NONE | ERROR.
set -u
# r28 run (2026-12-19 07:38, VERDICT NONE, every mode rc=124 with no output): uifscan never ran.
# Each mode wrapped "flock <GPU lock>" inside its 20 s timeout, so a GPU job holding the lock
# (another lane's run started right after the cmdup bench ended at 07:38:10) used up every timeout
# in the lock wait; and command-fan-max was called without "--", which would have exited 64 with
# its usage text had flock ever returned. Now: one lock for the whole scan, taken up front with
# its own wait and a distinct verdict; "--" for command-fan-max; the per-mode timeout covers only
# uifscan, which prints line-buffered, timestamped steps; a --dry pass first shows the V3D render
# and AddFB2 work on the booted kernel before any modeset.
H=/home/steamos/claude-hw; KIT=${KIT:-$H/kit-h22}; BIN=$H/bin/uifscan; LOG=$H/runs/uifscan.log
LOCK=/home/steamos/claude-gpu.lock; LOCKWAIT=${LOCKWAIT:-120}; MODETIMEOUT=${MODETIMEOUT:-30}
param=/sys/module/vc4/parameters/uif_pitch_mode
if [ -z "${UIFSCAN_LOCKED:-}" ]; then
  mkdir -p $H/runs; exec > >(tee $LOG) 2>&1
  echo "UIFSCAN start $(date -Is) kernel $(uname -r); waiting up to ${LOCKWAIT}s for the GPU lock"
  fan=$(command -v command-fan-max || true)
  if [ -n "$fan" ]; then
    flock -E 75 -w $LOCKWAIT $LOCK $fan -- env UIFSCAN_LOCKED=1 bash "$0" "$@"; rc=$?
  else
    flock -E 75 -w $LOCKWAIT $LOCK env UIFSCAN_LOCKED=1 bash "$0" "$@"; rc=$?
  fi
  [ $rc = 75 ] && echo "UIFSCAN VERDICT ERROR: GPU lock busy for ${LOCKWAIT}s ($LOCK held by another run); nothing ran, retry when the GPU is free"
  exit $rc
fi
echo "UIFSCAN locked $(date -Is)"
[ -w $param ] || { echo "UIFSCAN VERDICT ERROR: no writable $param (patched kernel not booted, or not root)"; exit 1; }
[ -x $BIN ] || { echo "UIFSCAN VERDICT ERROR: $BIN missing"; exit 1; }
cnt() { dmesg | grep -c "v3d.*Resetting GPU\|vc4.*\(error\|underrun\|timed out\|flip_done\)\|drm.*ERROR"; }
run() { env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD __EGL_VENDOR_LIBRARY_FILENAMES=$KIT/egl.json LD_LIBRARY_PATH=$KIT \
          timeout -k 2 $MODETIMEOUT $BIN "$@"; }
before=$(cnt); old=$(cat $param); found=""
echo "=== dry (no modeset)"; run --dry; rc=$?; echo "rc=$rc"
[ $rc = 0 ] || { echo "UIFSCAN VERDICT ERROR: the dry pass failed (rc=$rc), no modeset tried"; exit 1; }
for m in 0 1 2 3; do
  echo $m > $param
  echo "=== uif_pitch_mode=$m $(date +%T)"
  run --wb; rc=$?
  echo "rc=$rc$([ $rc = 124 ] && echo " (timed out after ${MODETIMEOUT}s; the last UIFSCAN line above is the step it hung in)")"
  [ $rc = 0 ] && [ -z "$found" ] && found=$m
  [ $(cnt) -gt $before ] && { echo "UIFSCAN stop: v3d reset or vc4/drm error in dmesg"; dmesg | tail -20; break; }
done
echo $old > $param
d=$(( $(cnt) - before ))
if [ $d -gt 0 ]; then echo "UIFSCAN VERDICT ERROR: $d v3d resets / vc4 errors (dmesg above)"
elif [ -n "$found" ]; then echo "UIFSCAN VERDICT mode=$found matches the card exactly; 0 resets"
else echo "UIFSCAN VERDICT NONE: no reading matched (see per-mode lines); 0 resets"; fi

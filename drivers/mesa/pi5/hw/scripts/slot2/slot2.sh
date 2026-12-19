#!/bin/bash
# hw lane reset-slot-2 runner (coordinator approval 2026-12-19): the six probes that may hang.
# Waits for both gates, ~/claude-hw/GO-RESET (created only on the coordinator's word) and
# ~/claude-opencl/RESET-SLOT2-DONE, then runs, lowest risk first, each file in its own GPU lock
# window (pi-probes.sh / pi-multi.sh stop a file at its first GPU reset):
#   f4 sampler bit 57 on integer textures, f1 GS header stream bits, f6 Draw Index base vertex /
#   draw ID, f5 VPM sweep (highest values first, stops at the first deadlock), f2 ASTC codes 78-95,
#   f7 Rasterizer Oversample Mode 2 and 3 (msaaprobe, kit-h24p; coordinator 2026-12-19).
#   f3 raster sampling bits.
# Between files it waits up to 90 s for plasmashell. After each file it scans dmesg: a kernel
# oops, BUG or call trace stops everything (STOP_OOPS); MMU faults are recorded.
# When done: removes GO-RESET, writes ~/claude-hw/RESET-SLOT-DONE.
# Run: systemd-run --user --unit=claude-hw-slot2 --collect bash ~/claude-hw/slot2/slot2.sh
# Test without the GPU: DRY=1 GATE_DIR=<dir> bash slot2.sh  (fake gates, echoes the steps)
set -u
H=$HOME/claude-hw; S=$H/slot2; KIT=${KIT:-$H/kit-h23p}
GO=${GATE_DIR:-$H}/GO-RESET; OCL=${GATE_DIR:-$HOME/claude-opencl}/RESET-SLOT2-DONE
OUT=${OUT:-$H/runs/slot2}; mkdir -p $OUT; LOG=$OUT/steps
log() { echo "$(date +%H:%M:%S) $*" | tee -a $LOG; }
run() { if [ -n "${DRY:-}" ]; then log "DRY $*"; else log "RUN $*"; ( cd $H && "$@" ) >> $LOG 2>&1; fi; }
waitplasma() {
  [ -n "${DRY:-}" ] && { log "DRY wait plasmashell"; return; }
  for i in $(seq 90); do pgrep -u "$(id -u)" -x plasmashell > /dev/null && { log "plasmashell up after ${i}s"; return; }; sleep 1; done
  log "plasmashell not up after 90 s"
}
oops0=$(dmesg | grep -cE "Oops|BUG:|Internal error|Call trace|kernel BUG")
mmu0=$(dmesg | grep -ciE "v3d.*(mmu|page fault)")
check() {
  local o m; o=$(dmesg | grep -cE "Oops|BUG:|Internal error|Call trace|kernel BUG"); m=$(dmesg | grep -ciE "v3d.*(mmu|page fault)")
  log "CHECK after $1: resets so far $(dmesg | grep -c 'v3d.*Resetting GPU'), new mmu lines $((m - mmu0)), new oops lines $((o - oops0))"
  if [ $o -gt $oops0 ]; then
    dmesg | grep -E -A20 "Oops|BUG:|Internal error|Call trace|kernel BUG" | tail -60 > $OUT/oops.txt
    log "STOP_OOPS after $1: kernel oops/BUG in dmesg, see $OUT/oops.txt; nothing more runs"
    touch $OUT/STOP_OOPS; rm -f $GO; exit 3
  fi
}
log "WAIT gates $GO and $OCL"
for i in $(seq 1 1440); do [ -e $GO ] && [ -e $OCL ] && break; sleep ${GATE_POLL:-20}; done
[ -e $GO ] && [ -e $OCL ] || { log "gates never opened, nothing ran"; exit 1; }
log "GATES open; kit $KIT"
for f in f4-bit57 f1-gs f6-bv f5-vpm f2-astc f3-raster f7-oversample; do
  [ -e $GO ] || { log "GO-RESET removed: stopping before $f"; break; }
  waitplasma
  if [ $f = f5-vpm ]; then
    run env MAXRESETS=1 bash $H/pi-multi.sh gl $KIT $S/slot-$f.spec $OUT/$f
  else
    run env PROBE_TIMEOUT=10 bash $H/pi-probes.sh $KIT $S/slot-$f.cmds $OUT/$f
  fi
  check $f
done
rm -f $GO
log "DONE"; date > ${GATE_DIR:-$H}/RESET-SLOT-DONE

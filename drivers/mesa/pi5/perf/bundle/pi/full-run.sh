#!/bin/bash
# R-0687 full conformance run on the Pi, unattended (systemd --user unit claude-perf-chainfull-RUN).
#   full-run.sh F        F = ~/claude-perf/full/RUN (kit/ and plan from start.sh)
# Walks F/plan.tsv; every slice is one locked GPU job under 19 min:
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 slice.sh
# Nothing waits inside the lock. Between slices (outside it): V3D reset check (a new "Resetting GPU" STOPS the run, as
# the coordinator asked), disk guard (< 2 GB free stops), heat wait (>= 80 C). Resumable: start it again and finished
# work is skipped. Status for readers: F/STATUS (one screen), F/SUMMARY.txt, F/progress.log.
set -u
F=$(cd "$1" && pwd); H=$(cd "$(dirname "$0")" && pwd)
log(){ echo "$(date -u +%FT%TZ) $*" | tee -a "$F/progress.log"; }
resets(){ journalctl -k -b --no-pager 2>/dev/null | grep -c "Resetting GPU"; }
temp(){ echo $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 )); }
summ(){ python3 -I "$H/summary.py" "$F" > "$F/SUMMARY.tmp" 2>&1 && mv "$F/SUMMARY.tmp" "$F/SUMMARY.txt"; }
status(){ { echo "R-0687 full run $(basename "$F")  updated $(date -u +%FT%TZ)  state=$1"; echo "unit=${UNIT:-?}  item=${2:-}  temp=$(temp)C  disk_free=$(df -h "$F" | awk 'NR==2{print $4}')  v3d_resets_since_start=$(( $(resets) - R0 ))"
  echo "items done $(ls "$F"/items/*/DONE 2>/dev/null | wc -l) of $(wc -l < "$F/plan.tsv")"; head -40 "$F/SUMMARY.txt" 2>/dev/null; } > "$F/STATUS.tmp"; mv "$F/STATUS.tmp" "$F/STATUS"; }
R0=$(cat "$F/resets0" 2>/dev/null || { resets | tee "$F/resets0"; })
log "start: $(wc -l < "$F/plan.tsv") items, resets at start $R0"
while read -r id; do
  D=$F/items/$id
  while [ ! -e "$D/DONE" ]; do
    [ -e "$F/STOP" ] && { log "STOP present: $(cat "$F/STOP")"; summ; status STOPPED "$id"; exit 3; }
    free=$(df -k "$F" | awk 'NR==2{print $4}'); [ "$free" -lt 2000000 ] && { echo "disk free ${free} kB < 2 GB" > "$F/STOP"; continue; }
    while [ "$(temp)" -ge 80 ]; do status COOLING "$id"; sleep 60; done
    status RUNNING "$id"; r0=$(resets); t0=$(date +%s)
    if [ "$(cat "$D/kind")" = selflock ]; then   # takes the GPU lock itself, one <19-min part per turn
      (cd "$(cat "$D/cwd")" && bash -c "$(cat "$D/cmd")") > "$D/log" 2>&1; rc=$?
      echo "rc=$rc	$(grep -c 'rc=0' "$D/out/parts.txt" 2>/dev/null) parts rc=0 of $(grep -c '^PART' "$D/out/parts.txt" 2>/dev/null)" > "$D/result"; touch "$D/DONE"
    else
    flock "$HOME/claude-gpu.lock" command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 "$H/slice.sh" "$F" "$id" > /dev/null 2>&1; rc=$?
    fi
    r1=$(resets)
    log "$id slice rc=$rc $(( $(date +%s) - t0 ))s temp=$(temp)C"
    if [ "$r1" -gt "$r0" ]; then
      v=$(tail -1 "$D/crashes.tsv" 2>/dev/null | cut -f3)
      printf '%s\t%s\t%s\t%s\n' "$(date -u +%FT%TZ)" "$id" "$((r1 - r0))" "${v:-?}" >> "$F/resets.tsv"
      echo "V3D reset during $id (case ${v:-?}): run stopped for the coordinator" > "$F/STOP"; log "$(cat "$F/STOP")"
    fi
    if [ $rc = 124 ] || [ $rc = 137 ]; then   # the outer 19-min cap fired: count it, give up on the item after 3
      o=$(( $(cat "$D/outer" 2>/dev/null || echo 0) + 1 )); echo $o > "$D/outer"
      [ $o -ge 3 ] && { echo "outer timeout x3 (rc $rc)" > "$D/result"; touch "$D/DONE"; }
    fi
    summ
  done
done < "$F/plan.tsv"
summ; status FINISHED; log "all items done"

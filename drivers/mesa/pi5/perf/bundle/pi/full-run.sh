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
python3 -I "$H/summary.py" "$F" --check-plan || exit 3
log(){ echo "$(date -u +%FT%TZ) $*" | tee -a "$F/progress.log"; }
resets(){ (set -o pipefail; journalctl -k -b --no-pager 2>/dev/null | LC_ALL=C awk 'tolower($0) ~ /resetting gpu/{n++} END{print n+0}'); }
temp(){ echo $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 )); }
summ(){ python3 -I "$H/summary.py" "$F" > "$F/SUMMARY.tmp" 2>&1 && mv "$F/SUMMARY.tmp" "$F/SUMMARY.txt"; }
status(){ { echo "R-0687 full run $(basename "$F")  updated $(date -u +%FT%TZ)  state=$1"; echo "unit=${UNIT:-?}  item=${2:-}  temp=$(temp)C  disk_free=$(df -h "$F" | awk 'NR==2{print $4}')  v3d_resets_since_start=$delta"
  echo "items done $(ls "$F"/items/*/DONE 2>/dev/null | wc -l) of $(wc -l < "$F/plan.tsv")"; head -40 "$F/SUMMARY.txt" 2>/dev/null; } > "$F/STATUS.tmp"; mv "$F/STATUS.tmp" "$F/STATUS"; }
stop_run(){
  # Keep the first stop reason even if a reset and an operator STOP coincide.
  if [ ! -e "$F/STOP" ]; then (set -C; echo "$1" > "$F/STOP"); fi
  log "STOP present: $(cat "$F/STOP")"
  summ; status STOPPED "${2:-}"; exit 3
}
check_run(){
  local count v=?
  count=$(resets) || { delta=?; stop_run "kernel reset count unavailable" "$1"; }
  delta=$((count - R0))
  if [ "$delta" -gt 0 ]; then
    # Only one newly appended open case from this slice is useful context.
    # Missing and NotRun rows are bookkeeping, not evidence of a crash.
    if [ -n "$1" ] && [ -f "$D/crashes.tsv" ]; then
      v=$(awk -F '\t' -v prev="$rows" -v part="$part" '
        NR == prev+1 && NF == 3 && $1 == part && ($2 ~ /^Crash\(rc=[0-9]+\)$/ || $2 == "Timeout") { name=$3 }
        END { if (NR == prev+1) print name }' "$D/crashes.tsv")
    fi
    printf '%s\t%s\t%s\t%s\n' "$(date -u +%FT%TZ)" "${1:-?}" "$delta" "${v:-?}" >> "$F/resets.tsv"
    stop_run "V3D reset (item ${1:-?}, open case ${v:-?}): run stopped for the coordinator" "$1"
  fi
  [ "$delta" -lt 0 ] && stop_run "kernel reset count decreased" "$1"
  [ ! -e "$F/STOP" ] || stop_run "" "$1"
}
delta=?
[ ! -e "$F/STOP" ] || stop_run ""
if [ -e "$F/resets0" ]; then
  R0=$(cat "$F/resets0")
  [[ "$R0" =~ ^(0|[1-9][0-9]*)$ ]] || stop_run "invalid reset baseline"
else
  R0=$(resets) || stop_run "kernel reset count unavailable"
  echo "$R0" > "$F/resets0" || stop_run "cannot record reset baseline"
fi
log "start: $(wc -l < "$F/plan.tsv") items, resets at start $R0"
while read -r id; do
  D=$F/items/$id
  while [ ! -e "$D/DONE" ]; do
    check_run ""
    free=$(df -k "$F" | awk 'NR==2{print $4}'); [ "$free" -lt 2000000 ] && stop_run "disk free ${free} kB < 2 GB" "$id"
    while [ "$(temp)" -ge 80 ]; do status COOLING "$id"; sleep 60; check_run ""; done
    rows=0
    if [ -f "$D/crashes.tsv" ]; then rows=$(wc -l < "$D/crashes.tsv"); fi
    part=$(cat "$D/next" 2>/dev/null || echo 0)
    status RUNNING "$id"; t0=$(date +%s)
    if [ "$(cat "$D/kind")" = selflock ]; then   # takes the GPU lock itself, one <19-min part per turn
      (cd "$(cat "$D/cwd")" && bash -c "$(cat "$D/cmd")") > "$D/log" 2>&1; rc=$?
      echo "rc=$rc	$(grep -c 'rc=0' "$D/out/parts.txt" 2>/dev/null) parts rc=0 of $(grep -c '^PART' "$D/out/parts.txt" 2>/dev/null)" > "$D/result"; touch "$D/DONE"
    else
    flock "$HOME/claude-gpu.lock" command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 "$H/slice.sh" "$F" "$id" > /dev/null 2>&1; rc=$?
    fi
    log "$id slice rc=$rc $(( $(date +%s) - t0 ))s temp=$(temp)C"
    if [ $rc = 124 ] || [ $rc = 137 ]; then   # the outer 19-min cap fired: count it, give up on the item after 3
      o=$(( $(cat "$D/outer" 2>/dev/null || echo 0) + 1 )); echo $o > "$D/outer"
      [ $o -ge 3 ] && { echo "outer timeout x3 (rc $rc)" > "$D/result"; touch "$D/DONE"; }
    fi
    check_run "$id"
    summ
  done
done < "$F/plan.tsv"
summ; check_run ""; status FINISHED; log "all items done"

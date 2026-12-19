#!/bin/bash
# R-0687 full run: ONE slice (at most 18 min) of one plan item. Called by full-run.sh inside
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 slice.sh F ID
# Never waits or loops for anything outside its own work. Writes ITEM/DONE when the item is complete.
set -u
F=$1; id=$2; D=$F/items/$id; H=$(cd "$(dirname "$0")" && pwd); T=${SLICE_S:-1080}
kind=$(cat "$D/kind"); cwd=$(cat "$D/cwd"); cmd=$(cat "$D/cmd"); mapfile -t E < "$D/env"
mkdir -p "$F/home" "$F/rt"; chmod 700 "$F/rt"
note(){ echo "$(date -u +%FT%TZ) $id $*" | tee -a "$D/slices.log"; }
case $kind in
deqp)
  left=$(python3 -I "$H/state.py" remaining "$D"); [ "$left" = 0 ] && { touch "$D/DONE"; note "complete"; exit 0; }
  k=$(cat "$D/next" 2>/dev/null || echo 0); echo $((k + 1)) > "$D/next"; cp "$D/remaining.txt" "$D/part-$k.list"
  run="$cmd --deqp-caselist-file=$D/part-$k.list --deqp-log-filename=$D/part-$k.qpa"
  note "part $k: $left cases left"
  rc=0
  if [ -e "$D/display" ]; then
    # Private compositor + X server for EGL/X11 cases: own XDG_RUNTIME_DIR, own socket and display, bundled driver.
    cat > "$D/part-$k.sh" <<W
#!/bin/sh
Xwayland :97 -noreset -nolisten tcp > '$D/part-$k.xwayland' 2>&1 &
xw=\$!
for i in \$(seq 100); do [ -S /tmp/.X11-unix/X97 ] && break; sleep 0.1; done
export DISPLAY=:97
cd '$cwd' && timeout $T $run
rc=\$?; kill \$xw 2>/dev/null; exit \$rc
W
    chmod 700 "$D/part-$k.sh"
    env XDG_RUNTIME_DIR="$F/rt" "${E[@]}" dbus-run-session kwin_wayland --virtual --width 1920 --height 1080 \
      --socket claude-full --exit-with-session "$D/part-$k.sh" > "$D/part-$k.stdout" 2> "$D/part-$k.stderr" || rc=$?
  else
    (cd "$cwd" && env -u DISPLAY -u WAYLAND_DISPLAY XDG_RUNTIME_DIR="$F/rt" "${E[@]}" timeout $T $run) > "$D/part-$k.stdout" 2> "$D/part-$k.stderr" || rc=$?
  fi
  out=$(python3 -I "$H/state.py" digest "$D" "$k"); ended=$(echo "$out" | sed -n 's/^ended=\([0-9]*\).*/\1/p'); victim=${out#*victim=}
  note "part $k exit $rc, $ended ended${victim:+, open case $victim}"
  if [ -n "$victim" ]; then
    if [ $rc = 124 ]; then   # the slice ended mid-case: run it again once, then record it as a timeout
      if grep -qxF "$victim" "$D/interrupted" 2>/dev/null; then printf '%s\t%s\t%s\n' "$k" Timeout "$victim" >> "$D/crashes.tsv"
      else echo "$victim" >> "$D/interrupted"; fi
    else printf '%s\t%s\t%s\n' "$k" "Crash(rc=$rc)" "$victim" >> "$D/crashes.tsv"; fi
    echo 0 > "$D/stuck"
  elif [ "$ended" = 0 ]; then
    s=$(( $(cat "$D/stuck" 2>/dev/null || echo 0) + 1 )); echo $s > "$D/stuck"; note "no case ran (rc $rc), try $s"
    if [ $s -ge 3 ]; then python3 -I "$H/state.py" remaining "$D" > /dev/null
      while read -r c; do printf '%s\t%s\t%s\n' "$k" "NotRun(rc=$rc)" "$c" >> "$D/crashes.tsv"; done < "$D/remaining.txt"; fi
  elif [ $rc = 0 ]; then   # dEQP finished its list: anything still listed is not in this binary
    python3 -I "$H/state.py" remaining "$D" > /dev/null
    while read -r c; do printf '%s\t%s\t%s\n' "$k" Missing "$c" >> "$D/crashes.tsv"; done < "$D/remaining.txt"
  fi
  # keep the evidence small: compressed log, last lines of stdout (Pi disk is shared)
  [ -s "$D/part-$k.qpa" ] && zstd -q -T2 --rm -f "$D/part-$k.qpa"; rm -f "$D/part-$k.list"
  tail -200 "$D/part-$k.stdout" > "$D/part-$k.stdout.tail"; rm -f "$D/part-$k.stdout"
  [ "$(python3 -I "$H/state.py" remaining "$D")" = 0 ] && { touch "$D/DONE"; note "complete"; }
  exit 0;;
cl)
  [ -e "$D/HELD" ] && { echo "HELD	held.txt" > "$D/result"; touch "$D/DONE"; note "held for a reset slot"; exit 0; }
  bin=${cmd%% *}; args=${cmd#"$bin"}; [ "$args" = "$cmd" ] && args=
  t0=$(date +%s); rc=0
  (cd "$cwd/$(dirname "$bin")" && env "${E[@]}" timeout $T "./$(basename "$bin")" $args) > "$D/log" 2>&1 || rc=$?
  summ=$(grep -aE "^(PASSED|FAILED) |FAILED [0-9]+ of|PASSED [0-9]+ of|[Nn]ot supported" "$D/log" | tail -1 | cut -c1-160)
  st=Pass; [ $rc != 0 ] && st="Fail(rc=$rc)"; [ $rc = 124 ] && st="Timeout(>${T}s, incomplete)"; echo "$summ" | grep -q "FAILED" && st="Fail(rc=$rc)"
  printf '%s\t%s\t%ss\t%s\n' "$st" "$(cat "$D/name")" "$(( $(date +%s) - t0 ))" "$summ" > "$D/result"
  touch "$D/DONE"; note "$(cat "$D/result")"; exit 0;;
lane)
  rc=0; (cd "$cwd" && env "${E[@]}" timeout $T bash -c "$cmd") > "$D/log" 2>&1 || rc=$?
  printf 'rc=%s\t%s\n' "$rc" "$(grep -aE 'PASS|FAIL|RESULT|pass=|fail=|bad=|SKIP' "$D/log" | tail -3 | tr '\n\t' '  ' | cut -c1-200)" > "$D/result"
  touch "$D/DONE"; note "$(cat "$D/result")"; exit 0;;
khr)
  rc=0; (cd "$cwd" && env "${E[@]}" ./suite.sh run "$cmd") > "$D/log" 2>&1 || rc=$?
  case $rc in 0) r=done;; 3) r="suspected V3D reset (suite.sh 3)";; 4) r="refused (suite.sh 4)";; *) r="rc=$rc";; esac
  t=$(( $(cat "$D/tries" 2>/dev/null || echo 0) + 1 )); echo $t > "$D/tries"
  if [ $rc = 0 ] || [ $rc = 3 ] || [ $rc = 4 ] || [ $t -ge 2 ]; then
    printf '%s\t%s\n' "$r" "$(cat "$HOME/claude-khronos/logs/final/$cmd.done" 2>/dev/null | tail -1 | cut -c1-200)" > "$D/result"; touch "$D/DONE"; fi
  note "$r (try $t)"; exit 0;;
esac

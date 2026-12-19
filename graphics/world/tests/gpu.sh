#!/bin/bash
# Windowed share/take checks and the two CPU-only helpers use the same selector.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ -z ${ENGINE:-}${GODOT:-}${COMMAND_ENGINE:-}${RENDERERS:-} ]] || { echo "Remove legacy world overrides" >&2; exit 78; }
kind=$1; shift
flags=()
case "$kind" in
  share|take)
    flags=(--disable-vsync --windowed --always-on-top --resolution 1600x900 --audio-driver Dummy)
    if [[ $1 == --fixed-fps && $2 == 60 ]]; then flags+=(--fixed-fps 60); shift 2; fi
    case "$2" in res://tests/pictures.gd|res://tests/missing.gd|res://tests/far.gd|res://tests/bench.gd) ;; *) exit 64;; esac ;;
  headless)
    flags=(--headless)
    case "$2" in res://tests/sums.gd|res://tests/sheet.gd) ;; *) exit 64;; esac ;;
  *) exit 64 ;;
esac
[[ $1 == --script && ( $# == 2 || $3 == -- ) ]] || exit 64
turn=${TURN:-$HOME/Developer/command-build/gpu-turn.sh}
held=no
# A doubled slash in HOME makes this runtime enumerate the project for user://.
parent=$(cd -P -- "${TMPDIR:-/private/tmp}" && pwd -P)
H=$(mktemp -d "${parent%/}/world-home.XXXXXX")
cleanup() {
  rc=$?
  if [[ $held == yes ]]; then "$turn" release gfx-world || rc=78; fi
  rm -rf "$H"
  exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP
if [[ $kind != headless ]]; then
  "$turn" "$kind" gfx-world "world graphics"
  held=yes
fi
# Resolve against this checkout and the caller's receipt before changing HOME.
for key in "${!GIT_@}"; do unset "$key"; done
unset PYTHONPATH PYTHONHOME
export PYTHONNOUSERSITE=1 GIT_NO_REPLACE_OBJECTS=1 GIT_NO_LAZY_FETCH=1 GIT_OPTIONAL_LOCKS=0
studio=$(../../../scripts/godot-bin.sh) || exit 78
[[ $studio == /* && -f $studio && -x $studio ]] || exit 78
export GODOT_ONE_FRAME=auto GODOT_ONE_MODE=full
if [[ $held == yes ]]; then export GODOT_ONE_TRACE=1; fi
rc=0
HOME=$H perl -e 'alarm 600; exec @ARGV or die $!' nice -n 10 "$studio" \
  --rendering-method one --rendering-driver vulkan --path . "${flags[@]}" "$@" >"$H/run" 2>&1 || rc=$?
# sums deliberately opens a missing folder. Label only its own diagnostic
# between those two passing assertions. Any other error remains fatal below.
if [[ $kind == headless && $2 == res://tests/sums.gd && $rc == 0 ]]; then
  awk '
    /^PASS picture: what the camera needs is loaded, bit by bit \([1-9][0-9]* waited for\)$/ {
      if (state != 0) exit 70
      state=1
    }
    $0 == "ERROR: no picture there: cut_picture makes one" {
      if (state != 1) exit 70
      state=2
      print "EXPECTED missing picture folder"
      next
    }
    $0 == "PASS picture: none where there is none" {
      if (state != 2) exit 70
      state=3
    }
    /^SUMS_(PASS|FAIL)/ {
      if (state != 3 || $0 !~ /^SUMS_PASS [1-9][0-9]* passed, 0 failed$/) exit 70
      state=4
    }
    {print}
    END {if (state != 4) exit 70}
  ' "$H/run" >"$H/checked" || { cat "$H/run"; exit 70; }
  mv "$H/checked" "$H/run"
fi
awk '!/^ONE_PRESENT / && (!/^ONE_FRAME / || !shown++)' "$H/run"
if grep -Eq '(^|[[:space:]])ERROR:' "$H/run"; then exit 70; fi
if [[ $held == yes ]]; then
  # One uses the Forward+ API method. Require positive One evidence separately.
  device='^Vulkan [0-9.]+ - Forward\+ - Using Device #[0-9]+: '
  [[ $(grep 'Using Device #' "$H/run") =~ $device ]] || exit 70
  [[ $(grep -Ec '^One mode: .* core ' "$H/run") == 1 ]] || exit 70
  grep -q '^One mode: full core (' "$H/run" || exit 70
  [[ $(grep '^WORLD_METHOD ' "$H/run") == 'WORLD_METHOD forward_plus vulkan' ]] || exit 70
  awk '/^ONE_FRAME / {
    if ($0 !~ /"core":"full"/ || $0 !~ /"driver":"[^"]*Mesa /) bad=1
    frames++
  } END {exit (bad || !frames)}' "$H/run" || exit 70
  if [[ $2 == res://tests/pictures.gd ]]; then
    if [[ $rc == 0 ]]; then grep -Eq '^PICTURES_PASS [1-9][0-9]* passed, 0 failed$' "$H/run" || exit 70; fi
  elif [[ $2 == res://tests/bench.gd && $rc == 0 ]]; then
    # bench.gd: 7 crowd, 4 ground, 6 plants, 10 water/picture, 2 icons, 10 fog.
    awk '
      /^TIME / {
        if (done) bad=1
        if (/^TIME set_poses, every part of (1000|5000) copies: [0-9]+\.[0-9]+ ms a call/) poses[$6]++
        else if (/ frame +[0-9]+\.[0-9]+ ms .* gpu +[0-9]+\.[0-9]+ ms +draws +[0-9]+/) rows++
        else bad=1
      }
      /^BENCH_PASS$/ {done++}
      END {exit (bad || done!=1 || rows!=39 || poses[1000]!=1 || poses[5000]!=1)}
    ' "$H/run" || exit 70
  fi
fi
exit "$rc"

#!/bin/bash
# The glyph atlas race (godotengine/godot#122206, the Pi 5 far-zoom crash): new glyphs every frame on GL Compatibility
# with a separate drawing thread. Opens a window. Last line GLYPH_RACE_PASS or GLYPH_RACE_FAIL.
#   run.sh GODOT GODOT_SOURCE [RUNS]   GODOT: a player built with opengl3=yes (use_asan=yes reports every bad read);
#                                       GODOT_SOURCE: its checkout, for thirdparty/fonts/DroidSansFallback.woff2
set -u
GODOT=$1 FONT=$2/thirdparty/fonts/DroidSansFallback.woff2 RUNS=${3:-10}
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
[[ -x $GODOT && -f $FONT ]] || { echo "GLYPH_RACE_FAIL no player or font" >&2; exit 2; }
WORK=$(mktemp -d) && trap 'rm -rf "$WORK"' EXIT
export ASAN_OPTIONS=${ASAN_OPTIONS:-detect_leaks=0:abort_on_error=1}
bad=0
for i in $(seq "$RUNS"); do
  t0=$SECONDS
  { HOME=$WORK/home XDG_DATA_HOME=$WORK/home timeout 900 "$GODOT" --path "$HERE" --rendering-driver opengl3 --render-thread separate \
    -- "$FONT" >"$WORK/out" 2>&1; } 2>/dev/null
  code=$?
  why=$(grep -m1 -oE 'AddressSanitizer: [a-z-]+|FATAL: [^\r]{0,80}|malloc\(\): [^\r]{0,60}' "$WORK/out")
  # Apple's GL driver can crash when another window takes the focus mid-draw: a separate fault, so it is named
  grep -q 'call the function `propagate_notification()`' "$WORK/out" && why="${why:-crash} after a focus change"
  if [[ $code -ne 0 || -n $why ]] || ! grep -q GLYPH_RACE_DONE "$WORK/out"; then
    bad=$((bad + 1)); cp "$WORK/out" "${LOGS:-$WORK}/glyph_race.$i.log" 2>/dev/null
  fi
  echo "run $i: exit $code ${why:-ok} $((SECONDS - t0)) s, $(grep -c GLYPH_RACE_FRAME "$WORK/out") of 6 progress lines"
done
[[ $bad -eq 0 ]] && echo "GLYPH_RACE_PASS runs=$RUNS" || { echo "GLYPH_RACE_FAIL bad=$bad/$RUNS"; exit 1; }

#!/bin/bash
# Marks exam games: grade.sh [NAME] FOLDER: one game, or each game in a folder of them.
CES=${CES:-$(cd "$(dirname "$0")/../.." && pwd)/dist/ces}; HERE=$(cd "$(dirname "$0")" && pwd); BAD=0
one() {
  local STEPS OUT; STEPS=$(cat "$HERE/$1.json")
  if OUT=$("$CES" check "{\"project\":\"$2\"}" 2>&1) && ! grep -q 'none yet' <<<"$OUT" &&
    OUT=$("$CES" play "{\"project\":\"$2\",\"headless\":true,\"restart\":true,\"steps\":$STEPS}" 2>&1) && ! grep -qE 'ERROR' <<<"$OUT"
  then echo "pass $1"; else echo "FAIL $1"; tail -8 <<<"$OUT" | cut -c1-300; BAD=1; fi
  "$CES" stop "{\"project\":\"$2\"}" >/dev/null
}
if [[ $# -eq 2 ]]; then one "$1" "$2"; else for F in "$HERE"/*.json; do N=$(basename "$F" .json); [[ ! -d $1/$N ]] || one "$N" "$1/$N"; done; fi
exit $BAD

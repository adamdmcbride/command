#!/bin/bash
# Pi: run each CTS case of LIST alone (one pi-cts.sh call each), so each case's stderr
# (driver warnings, V3D_PATCH_DEBUG rejection sites) is its own.
#   pi-one-cases.sh KIT LIST OUT        (from ~/claude-gl46; wrap in flock ~/claude-gpu.lock)
# CTS_ENV is passed to the CTS process (for example CTS_ENV=V3D_PATCH_DEBUG=1).
set -u
here=$(cd "$(dirname "$0")" && pwd); kit=$1 list=$2 out=$3
mkdir -p "$out"
while read -r c; do
  [ -n "$c" ] || continue
  n=${c##*.}; echo "$c" > "$out/$n.txt"
  LIMIT=200 "$here/pi-cts.sh" gl "$kit" "$out/$n.txt" "$out/$n" >/dev/null 2>&1
  st=$(grep -ah 'StatusCode=' "$out/$n"/part-*.qpa 2>/dev/null | sed 's/.*StatusCode="\([A-Za-z]*\)".*/\1/' | head -1)
  echo "== $c: ${st:-none} | $(grep -ah 'dropped\|MESA: warning\|MESA: error\|patch reject' "$out/$n"/part-*.stderr 2>/dev/null | grep -v Export | sort | uniq -c | tr -s ' ' | tr '\n' ';')"
done < "$list"

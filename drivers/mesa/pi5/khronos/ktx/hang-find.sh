#!/bin/bash
# Pi, inside one GPU job: runs <bin> on each file of <list> as its own process and reports every file during
# which the kernel logged a V3D "Resetting GPU for hang" (dmesg, read only). Usage: hang-find.sh <list> [bin]
# stderr gets START/END stamps (time, pid, file) per file, to match against kernel/v3d trace logs.
L=$1; BIN=${2:-$HOME/claude-khronos/ktx/ktxvk}
c() { dmesg 2>/dev/null | grep -c "Resetting GPU for hang"; }
echo "KIT ${KHR_KIT:-?} BIN $BIN"; n=0; h=0; T=$(mktemp)
while read -r f; do n=$((n+1)); a=$(c); t0=$(date +%T)
  echo "START $(date +%T.%N | cut -c1-12) $f" >&2
  timeout 30 $BIN "$f" > $T 2>&1 & P=$!; wait $P; rc=$?
  r=$(grep -E "^(PASS|FAIL|UNSUPPORTED)" $T | cut -c1-200); b=$(c)
  echo "END $(date +%T.%N | cut -c1-12) pid=$P rc=$rc $f" >&2
  [ "$b" != "$a" ] && { h=$((h+1)); echo "HANG x$((b-a)) $t0 $f :: $r"; }
done < $L
rm -f $T; echo "HANGFIND files=$n hang_files=$h"

#!/bin/bash
# shader-db compile run with Crocus on the Mac (compile only; under the GPU lock because it loads the CPU and opens the GPU).
# usage: sdb.sh <driver: cf|stock|/abs/kit> <out.txt> [shader dirs relative to sdb/shaders ...]
set -uo pipefail; umask 022
S=$(cd "$(dirname "$0")" && pwd); . "$S/drv-env.sh"; D=$1; OUT=$2; shift 2
cd ~/claude-intel-perf/sdb
dirs=(); if [ $# -gt 0 ]; then for d in "$@"; do dirs+=("shader-db/shaders/$d"); done; else dirs=(shader-db/shaders); fi
pkg=; for z in /sys/class/thermal/thermal_zone*; do [ "$(cat $z/type)" = x86_pkg_temp ] && pkg=$z/temp; done
for i in $(seq 1 300); do [ "$(cat $pkg)" -le 60000 ] && break; sleep 2; done
exec 9<"$HOME/command-hardware-test/iris16/run.lock"; flock -w 3600 9 || { echo "SDB_FAIL lock"; exit 44; }
exec 8</run/command-cooling.request; flock -s -w 60 8 || true
drv_env "$D" || exit 2
export LD_LIBRARY_PATH=${LD_LIBRARY_PATH:+$LD_LIBRARY_PATH:}/usr/lib
s=$EPOCHREALTIME
setsid ./shader-db-run -j 4 "${dirs[@]}" > "$OUT" 2> "$OUT.err" & p=$!
while kill -0 $p 2>/dev/null; do t=$(cat $pkg); [ "$t" -ge 97000 ] && { kill -KILL -- -$p; echo "SDB_FAIL hot $t"; exit 3; }; sleep 1; done
wait $p; rc=$?; e=$EPOCHREALTIME; flock -u 9
echo "SDB_DONE rc=$rc lines=$(wc -l < "$OUT") secs=$(echo "$e - $s" | bc 2>/dev/null || python3 -c "print($e-$s)") $OUT"

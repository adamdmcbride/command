#!/bin/bash
# R-0670 upchain timings on the Iris 5100 (private HasVK), one chain per process, cooled between.
# Locks: the shared Iris run lock and the cooling request (shared). A guard kills the bench at 85 C.
set -uo pipefail
cd "$(dirname "$0")"
OUT=${1:-results-iris.txt}; shift || true
exec 9<~/command-hardware-test/iris16/run.lock; flock -w 3600 9 || { echo "UPT_IRIS no run lock"; exit 44; }
exec 8</run/command-cooling.request; flock -s -w 600 8 || { echo "UPT_IRIS no cooling lock"; exit 45; }
pkg=$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done)
cool(){ for i in $(seq 1 150); do [ "$(cat $pkg/temp)" -le 55000 ] && break; sleep 2; done; }
m=$HOME/.local/share/command-os/iris/mesa27-7fb148e3-native-v
export LD_LIBRARY_PATH="$m/lib64" VK_DRIVER_FILES="$m/hasvk.json" VK_ICD_FILENAMES="$m/hasvk.json" XDG_CACHE_HOME=$PWD/cache
chains=${*:-$(grep '^chain ' chains.spec | cut -d' ' -f2)}
hot=0
: > $OUT
for c in $chains; do
  cool; s=$(cat $pkg/temp)
  ./upchain-x86_64 chains.spec $c > run.log 2>&1 &
  pid=$!
  while kill -0 $pid 2>/dev/null; do
    [ "$(cat $pkg/temp)" -ge 85000 ] && { kill $pid; hot=$((hot+1)); echo "HOT $c killed at $(cat $pkg/temp)" >> $OUT; }
    sleep 0.2
  done
  wait $pid; rc=$?
  grep -E "^(device|CHAIN|PASS)" run.log | grep -v "^device" | sed "s/\$/ start_mc=$s end_mc=$(cat $pkg/temp) rc=$rc/" >> $OUT
  [ $rc = 0 ] || tail -5 run.log >> $OUT
done
grep -m1 "^device" run.log >> $OUT
echo "UPT_IRIS_DONE chains=$(grep -c '^CHAIN' $OUT) hot=$hot" | tee -a $OUT

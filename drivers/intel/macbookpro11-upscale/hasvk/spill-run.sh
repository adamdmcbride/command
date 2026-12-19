#!/bin/bash
# Claude elk lane: compiler stats (instructions, spills, fills, cycles) for the walker replay, default SIMD.
set -uo pipefail; umask 077; ulimit -c 0
cd ~/command-hardware-test/cq95; R=$PWD/claude-quadrep; D=$PWD/claude-elk/stats-$(date +%H%M%S); mkdir -p "$D"
exec 9<../iris16/run.lock; flock -w 2400 9 || { echo "ELK_STATS lock timeout"; exit 44; }
pkg=; for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && pkg=$s; done
if pgrep -x 'deqp-vk|q2rtx|shader_runner|vq-div4' >/dev/null; then echo "ELK_STATS busy"; exit 47; fi
base=$HOME/.local/share/command-os/iris/mesa27-7fb148e3-native-v
cd "$R"; sha256sum -c --quiet hashes-4.sha256 || exit 9
for drv in base l3; do
  if [ $drv = base ]; then export LD_LIBRARY_PATH="$base/lib64" VK_DRIVER_FILES="$base/hasvk.json" VK_ICD_FILENAMES="$base/hasvk.json"
  else export LD_LIBRARY_PATH="$HOME/command-hardware-test/cq95/claude-elk/drv" VK_DRIVER_FILES="$HOME/command-hardware-test/cq95/claude-elk/drv/hasvk.json" VK_ICD_FILENAMES="$HOME/command-hardware-test/cq95/claude-elk/drv/hasvk.json"; fi
  export MESA_SHADER_CACHE_DISABLE=true
  for i in $(seq 1 60); do test "$(cat $pkg/temp)" -le 60000 && break; sleep 2; done
  ( while sleep 1; do t=$(cat $pkg/temp); [ "$t" -ge 85000 ] && { pkill -x vq-div4; echo "GUARD stop $t" >> "$D/$drv.guard"; }; done ) & g=$!
  INTEL_DEBUG=cs COMMAND_REPLAY_TIMING=3 timeout 150 ./vq-div4 ../../cq91/full.cqr replay-step.spv "$D/out.bin" > "$D/$drv.log" 2>&1; rc=$?
  kill $g 2>/dev/null
  v=$(./vq-div4 --verify ../../cq91/full.cqr "$D/out.bin" 2>&1 | tail -1)
  echo "== $drv rc=$rc verify=[$v] peak=$(cat $pkg/temp)"
  grep -E "replay_" "$D/$drv.log" | tail -3
  grep -E "SIMD[0-9]+ shader:" "$D/$drv.log" | sed -E 's/ *$//' | sort | uniq -c | sort -rn | head -12
done
rm -f "$D"/*.bin; echo "ELK_STATS_DONE $D"

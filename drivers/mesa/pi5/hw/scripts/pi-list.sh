#!/bin/bash
# Pi: one GL/ES or VK CTS case list against a private kit, under the shared GPU lock, time-boxed.
#   pi-list.sh gl|vk KIT LIST OUT [BOX seconds, default 1080]
# Counts v3d GPU resets inside this run's own lock window only (other lanes hang the GPU too).
set -u
# Under chain.sh (HWLOCKED=1) the lock is already held.
if [ -n "${HWLOCKED:-}" ]; then LK=""; else LK="flock $HOME/claude-gpu.lock command-fan-max --"; fi
H=$HOME/claude-hw; api=$1; kit=$(cd "$2" && pwd); list=$(readlink -f "$3"); out=$4; box=${5:-1080}
mkdir -p "$out"; out=$(cd "$out" && pwd)
$LK env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
  XDG_CACHE_HOME=$H/home/cache DEQP_WATCHDOG=${DEQP_WATCHDOG:-enable} \
  bash -c 'cut -d" " -f1 /proc/uptime > "$1/up0"; timeout '"$box"' bash '"$H"'/cts/run-list.sh "$2" "$3" "$4" "$1/r" '"${EXTRA:-}"'; rc=$?; cut -d" " -f1 /proc/uptime > "$1/up1"; echo $rc > "$1/rc"' _ "$out" "$api" "$kit" "$list"
u0=$(cat "$out/up0"); u1=$(cat "$out/up1")
dmesg | grep 'v3d.*Resetting GPU' | tr -d '[]' | awk -v a="$u0" -v b="$u1" '$1>=a && $1<=b' > "$out/resets"
secs=$(awk -v a="$u0" -v b="$u1" 'BEGIN{printf "%d", b-a}')
echo "LIST $(basename "$list") rc=$(cat "$out/rc") secs=$secs $(cat "$out"/r/part-*.qpa 2>/dev/null | grep -o 'StatusCode="[A-Za-z]*"' | sort | uniq -c | tr -s ' \n' ' ') gpu_resets=$(wc -l < "$out/resets")" | tee "$out/verdict"

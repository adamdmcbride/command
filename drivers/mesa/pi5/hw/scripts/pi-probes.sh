#!/bin/bash
# pi-probes.sh KIT CMDFILE OUT: runs each line of CMDFILE ("ENV=.. ./probe args") with the
# kit's libraries, one GPU lock for the whole file, 10 s timeout per line.
# Stops at the first GPU reset inside the window. Output: OUT/NNN.txt per line + OUT/verdict.
set -u
# Under chain.sh (HWLOCKED=1) the lock is already held.
if [ -n "${HWLOCKED:-}" ]; then LK=""; else LK="flock $HOME/claude-gpu.lock command-fan-max --"; fi
H=$HOME/claude-hw; kit=$(cd "$1" && pwd); cmds=$(readlink -f "$2"); out=$3
mkdir -p "$out"; out=$(cd "$out" && pwd)
$LK env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
  PROBE_TIMEOUT=${PROBE_TIMEOUT:-10} bash -c '
  kit=$1 cmds=$2 out=$3
  cut -d" " -f1 /proc/uptime > $out/up0
  base=$(dmesg | grep -c "v3d.*Resetting GPU")
  n=0
  while IFS= read -r line; do
    [ -z "$line" ] && continue; n=$((n+1)); f=$(printf "%s/%03d.txt" $out $n)
    echo "CMD $line" > $f
    ( cd $kit && env __EGL_VENDOR_LIBRARY_FILENAMES=$kit/egl.json LD_LIBRARY_PATH=$kit MESA_SHADER_CACHE_DISABLE=true \
        timeout -k 2 ${PROBE_TIMEOUT:-10} bash -c "$line" ) >> $f 2>&1; echo "RC $?" >> $f
    now=$(dmesg | grep -c "v3d.*Resetting GPU")
    if [ $now -gt $base ]; then echo "GPU_RESET after line $n" >> $f; echo "STOPPED_RESET $n" > $out/stop; break; fi
  done < $cmds
  cut -d" " -f1 /proc/uptime > $out/up1' _ "$kit" "$cmds" "$out"
echo "PROBES $(basename $cmds) lines=$(ls $out/[0-9]*.txt | wc -l) $(cat $out/stop 2>/dev/null || echo no_reset)" | tee $out/verdict

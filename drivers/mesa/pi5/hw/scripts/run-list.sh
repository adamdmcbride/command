#!/usr/bin/env bash
# Pi: run an explicit CTS case list against one private Mesa kit, resuming after crashes.
#   run-list.sh vk|gl KIT LIST OUT [extra args]
# vk runs ~/cts-combined/suite/deqp-vk; gl runs ~/claude-combined/glcts/glcts (EGL).
# Private kwin_wayland --virtual + Xwayland, nothing installed. Fan: the caller wraps this in command-fan-max.
set -euo pipefail
api=$1; kit=$(cd "$2" && pwd); list=$(readlink -f "$3"); out=$4; shift 4; extra="$*"
mkdir -p "$out"; out=$(cd "$out" && pwd)
zone=/sys/class/thermal/thermal_zone0
temp(){ echo $(( $(cat $zone/temp) / 1000 )); }
gfx=/opt/command-os/graphics/current; gfx_real=$(readlink -f "$gfx"); vkbin=$HOME/cts-combined/bin; here=$(cd "$(dirname "$0")" && pwd)
if [ "$api" = vk ]; then
  dir=$HOME/cts-combined/suite; exe=./deqp-vk
  envs="VK_DRIVER_FILES=$kit/icd.json LD_LIBRARY_PATH=$vkbin"
  common="--deqp-log-images=disable --deqp-log-shader-sources=disable --deqp-watchdog=enable --deqp-terminate-on-device-lost=enable"
else
  dir=$HOME/claude-combined/glcts; exe=./glcts
  envs="__EGL_VENDOR_LIBRARY_FILENAMES=$kit/egl.json LD_LIBRARY_PATH=$kit MESA_SHADER_CACHE_DISABLE=true"
  common="--deqp-log-images=disable --deqp-log-shader-sources=disable --deqp-watchdog=${DEQP_WATCHDOG:-enable} --deqp-gl-context-type=egl"
fi
log(){ echo "$(date -u +%FT%TZ) $*" | tee -a "$out/run.log"; }
cp "$list" "$out/cases.txt"; total=$(wc -l <"$out/cases.txt"); log "$api $(basename "$kit") $total cases"
stuck=0
while :; do
  left=$(python3 -I "$here/cts-state.py" "$out" remaining); [ "$left" -eq 0 ] && break
  k=$(find "$out" -maxdepth 1 -name "part-*.sh" | wc -l)
  while [ "$(temp)" -ge 80 ]; do log "hot $(temp)C, waiting"; sleep 60; done
  log "part $k with $left cases left, temp $(temp)C"; rc=0
  cat >"$out/part-$k.sh" <<WRAP
#!/bin/sh
Xwayland :93 -noreset -nolisten tcp >'$out/part-$k.xwayland' 2>&1 &
xw=\$!
for i in \$(seq 100); do [ -S /tmp/.X11-unix/X93 ] && break; sleep 0.1; done
export DISPLAY=:93
cd '$dir' && { env $envs stdbuf -oL $exe --deqp-caselist-file='$out/part-$k.list' --deqp-log-filename='$out/part-$k.qpa' $common $extra; echo \$? > '$out/part-$k.rc'; } | while IFS= read -r l; do case "\$l" in "Test case"*) echo "\$(cut -d" " -f1 /proc/uptime) \$l";; esac; done > '$out/part-$k.times'
rc=\$(cat '$out/part-$k.rc'); kill \$xw 2>/dev/null; exit \$rc
WRAP
  chmod 700 "$out/part-$k.sh"; cp "$out/remaining.txt" "$out/part-$k.list"
  timeout 10h env __EGL_VENDOR_LIBRARY_FILENAMES="$gfx/share/glvnd/egl_vendor.d/50_mesa.json" \
    LIBGL_DRIVERS_PATH="$gfx/lib/dri" GBM_BACKENDS_PATH="$gfx/lib/gbm" LD_LIBRARY_PATH="$vkbin:$gfx/lib" \
    bwrap --dev-bind / / --ro-bind "$vkbin/libgallium-27.0.0-devel.so" "$gfx_real/lib/libgallium-27.0.0-devel.so" \
    --die-with-parent -- dbus-run-session kwin_wayland --virtual --width 1920 --height 1080 \
    --socket "claude-$api" --exit-with-session "$out/part-$k.sh" >"$out/part-$k.stdout" 2>"$out/part-$k.stderr" || rc=$?
  ended=$(grep -a -c '^#endTestCaseResult' "$out/part-$k.qpa" 2>/dev/null || true); ended=${ended:-0}
  victim=$(python3 -I "$here/cts-state.py" "$out" victim "$out/part-$k.qpa")
  log "part $k exit $rc, $ended cases finished"
  if [ -n "$victim" ]; then
    printf '%s\t%s\t%s\n' "$k" "$rc" "$victim" >>"$out/crashes.txt"; log "crash at $victim (exit $rc)"; stuck=0
  elif [ "$rc" -ne 0 ]; then
    stuck=$((stuck + 1)); log "exit $rc before any case began ($stuck)"; [ "$stuck" -ge 3 ] && { log "no progress, stopping"; exit 3; }
  else
    # Nothing left running: dEQP finished the list. Cases it never began are not in this package.
    python3 -I "$here/cts-state.py" "$out" remaining >/dev/null
    while read -r c; do printf '%s\t%s\t%s\n' "$k" missing "$c" >>"$out/crashes.txt"; done <"$out/remaining.txt"
    log "dEQP finished; $(wc -l <"$out/remaining.txt") listed cases not in the package"
    stuck=$((stuck + 1)); [ "$stuck" -ge 3 ] && { log "no progress, stopping"; exit 3; }
  fi
  sleep 5
done
touch "$out/DONE"; log "done"

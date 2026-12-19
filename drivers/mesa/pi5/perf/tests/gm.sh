#!/bin/bash
# One Gaming Mode game run (R-0686) through the Pi session's harness ~/claude-pi/desktops/run-desktops.sh, unchanged,
# with the driver under test given to the game only (GAME_ENV; Gamescope and KDE keep the system driver).
#   gm.sh NAME PREFIX OUTDIR [VK_ICD_JSON]       env: GODOT, RENDER_DRIVER (harness defaults otherwise)
# PREFIX is a mesa-command style prefix (lib/, lib/dri, lib/gbm), or "system" for no driver variables at all.
# The calling unit already holds ~/claude-gpu.lock, so the harness gets a private GPU_LOCK. Results key: "gaming-mode",
# kwin 6.6.2-1.2 (since 2026-12-19 06:29); never mixed with X11 or gamescope-nested numbers.
set -u
n=$1; P=$2; O=$3; icd=${4:-}; d=$O/$n; mkdir -p "$d"
ge=
if [ "$P" != system ]; then
  P=$(cd "$P" && pwd); lib=$P/lib; [ "$P" = /usr ] && lib=/usr/lib
  echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$lib/libEGL_mesa.so.0\"}}" > "$d/egl.json"
  echo "{\"file_format_version\":\"1.0.1\",\"ICD\":{\"api_version\":\"1.3.370\",\"library_arch\":\"64\",\"library_path\":\"$lib/libvulkan_broadcom.so\"}}" > "$d/vk.json"
  [ -n "$icd" ] && cp "$icd" "$d/vk.json"
  ge="LD_LIBRARY_PATH=$lib LIBGL_DRIVERS_PATH=$lib/dri GBM_BACKENDS_PATH=$lib/gbm __EGL_VENDOR_LIBRARY_FILENAMES=$d/egl.json __GLX_VENDOR_LIBRARY_NAME=mesa VK_DRIVER_FILES=$d/vk.json"
fi
echo "== $n start $(date -Is) temp_mC=$(cat /sys/class/thermal/thermal_zone0/temp) cma_kB=$(awk '/^CmaFree/{print $2}' /proc/meminfo) prefix=$P icd=${icd:-prefix} godot=${GODOT:-harness default} render=${RENDER_DRIVER:-harness default}"
r0=$(journalctl -k -b --no-pager 2>/dev/null | grep -ci "v3d.*reset")
GPU_LOCK=$HOME/claude-perf/desktops-inner.lock SETUPS=gaming-mode RETRY=0 COOL_MAX_S=${COOL_MAX_S:-120} GAME_ENV="$ge" OUT=$d/desktops \
  $HOME/claude-pi/desktops/run-desktops.sh > "$d/harness.out" 2>&1; rc=$?
r1=$(journalctl -k -b --no-pager 2>/dev/null | grep -ci "v3d.*reset")
echo "== $n rc=$rc v3d_resets_during=$((r1 - r0)) end $(date -Is) temp_mC=$(cat /sys/class/thermal/thermal_zone0/temp)"
tail -4 "$d/harness.out" | cut -c1-240; cat "$d"/desktops/results.txt 2>/dev/null | cut -c1-240
[ $((r1 - r0)) -gt 0 ] && { touch "$O/STOP"; echo "V3D reset during $n: STOP"; return 3 2>/dev/null || exit 3; }
exit $rc

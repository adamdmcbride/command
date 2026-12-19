#!/bin/bash
# Pi 5: one timed run of the Command battle benchmark (the Pi session's desktops benchmark, KDE setup:
# godot-clock3 + pi_bench4.gd, 1920x1080, battle 60, distance 6000, warmup 120, frames 300) on a chosen
# Mesa prefix, with temperature, V3D queue busy time (gpu_stats) and game CPU time around it.
#   pi-game.sh PREFIX OUTDIR [TAG]      PREFIX: a mesa-command style prefix (lib/, lib/dri, lib/gbm, share/)
# Run as: flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 pi-game.sh ...
# The game reaches KDE only through the Pi session's command-kde-run (session settings from session.env). Nothing
# here reads KDE's /proc or writes to /run/command-kde; the game gets its own XDG_RUNTIME_DIR.
# The extension override is not applied by default any more: it cannot act on ES, and every run with it failed.
set -u
P=$(cd "$1" && pwd); out=$2; tag=${3:-run}; mkdir -p "$out"; out=$(cd "$out" && pwd)
SRC=/run/command-carrier/home/john/command-build/src
GODOT=${PIGAME_GODOT:-$HOME/claude-pi/bin/godot-oldgl}  # clock3 crashes under KDE on prefix-next (FBO incomplete, SIGSEGV); oldgl is the Pi session's KDE binary
mountpoint -q "$SRC/godot/bin" || { echo "PIGAME_HOLD $SRC/godot/bin is not bind-mounted (gdbin)"; exit 7; }
if pgrep -x deqp-vk >/dev/null || pgrep -x glcts >/dev/null || pgrep '^godot' >/dev/null; then echo "PIGAME_BUSY"; exit 8; fi
KR=/usr/local/bin/command-kde-run; KS=/run/command-kde/kde02
[ -r /run/command-kde/session.env ] && [ -S $KS ] || { echo "PIGAME_NOKDE KDE is not running (no session.env or kde02)"; exit 9; }
resets(){ journalctl -k -b --no-pager 2>/dev/null | grep -ci "v3d.*reset"; }; r0=$(resets)
# PIGAME_SYSTEM=1: the Pi session's exact setup (no driver variables at all: the system default provider).
# PIGAME_OVR: MESA_EXTENSION_OVERRIDE value (default none).
# PIGAME_RM: the renderer flags (default --rendering-method gl_compatibility, kept for comparable A/B numbers;
#   PIGAME_RM= gives Godot's default path, R-0681). PIGAME_VKICD: a Vulkan ICD json to use instead of the prefix's.
if [ "${PIGAME_SYSTEM:-0}" = 1 ]; then drv=(); else drv=(LD_LIBRARY_PATH="$P/lib" LIBGL_DRIVERS_PATH="$P/lib/dri" GBM_BACKENDS_PATH="$P/lib/gbm" __EGL_VENDOR_LIBRARY_FILENAMES="$out/$tag/egl.json" __GLX_VENDOR_LIBRARY_NAME=mesa VK_DRIVER_FILES="$out/$tag/vk.json"); fi
[ -n "${PIGAME_OVR:-}" ] && drv+=(MESA_EXTENSION_OVERRIDE="$PIGAME_OVR")
d=$out/$tag; mkdir -p "$d/home"
# R-0686: PIGAME_GAMESCOPE=1 runs the game in Gamescope nested in the live KDE session ("gamescope-nested"), launched
# the way the Pi session's run-desktops.sh does it (Gaming Mode's Gamescope build, its own runtime dir and /tmp,
# --force-composition: the build crashes on directly presented 1920x1080 frames) plus fullscreen 1920x1080, immediate
# flips and no frame limit. Gamescope runs on the system graphics provider with V3D_DEBUG=disable_tfu as in that
# harness; the driver under test is set only for the game inside it. Default 0: the direct X11 window in KDE.
if [ "${PIGAME_GAMESCOPE:-0}" = 1 ]; then
  GS=${PIGAME_GSBIN:-$HOME/.local/share/command-gaming-mode/gamescope}; mkdir -p "$d/rt" "$d/tmp"; chmod 700 "$d/rt"
  disp=()
  gs=(env -u DISPLAY -u XAUTHORITY XDG_RUNTIME_DIR="$d/rt" WAYLAND_DISPLAY="$KS"
      GAMESCOPE_SCRIPT_PATH="$(dirname "$GS")/scripts" V3D_DEBUG=disable_tfu
      /usr/local/bin/command-os-graphics -- bwrap --die-with-parent --dev-bind / / --bind "$d/tmp" /tmp --
      "$GS" --backend wayland -f -W 1920 -H 1080 -w 1920 -h 1080 --force-composition --immediate-flips --framerate-limit 0 --
      env -u V3D_DEBUG)
else
  mkdir -p "$d/rt"; chmod 700 "$d/rt"   # own runtime dir: nothing of ours writes into /run/command-kde (clients only connect)
  disp=(); gs=("$KR" --wait env XDG_RUNTIME_DIR="$d/rt")   # DISPLAY etc. from command-kde-run; the driver variables only for the game
fi
lib=$P/lib
cat > "$d/vk.json" <<J
{"file_format_version":"1.0.1","ICD":{"api_version":"1.3.370","library_arch":"64","library_path":"$lib/libvulkan_broadcom.so"}}
J
[ -n "${PIGAME_VKICD:-}" ] && cp "$PIGAME_VKICD" "$d/vk.json"
cat > "$d/egl.json" <<J
{"file_format_version":"1.0.0","ICD":{"library_path":"$lib/libEGL_mesa.so.0"}}
J
kdmabuf(){ echo n/a; }   # KDE's /proc is off limits
temp(){ echo $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 )); }
gs(){ awk 'NR>1{printf "%s=%s ", $1, $4}' /sys/class/drm/card*/device/gpu_stats 2>/dev/null; awk 'NR==2{print "ts="$2}' /sys/class/drm/card*/device/gpu_stats 2>/dev/null; }
echo "start $(date -u +%T) gamescope=${PIGAME_GAMESCOPE:-0} temp=$(temp)C fan=$(cat /sys/class/thermal/cooling_device0/cur_state 2>/dev/null)/$(cat /sys/class/thermal/cooling_device0/max_state 2>/dev/null) cma_kB=$(awk '/^CmaFree/{print $2}' /proc/meminfo) kwin_dmabufs=$(kdmabuf) gov=$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor) cpu_khz=$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq) prefix=$P" > "$d/summary.txt"
g0=$(gs)
cd "$SRC" || exit 1
here=$(dirname "$(readlink -f "$0")")
# Which Mesa libraries the game really maps (no mixing of two builds): read its maps 90 s in.
( sleep 90; g=$(pgrep -n -u "$(id -u)" -f "^$GODOT"); [ -n "$g" ] && grep -oE '/[^ ]*(libgallium|libEGL_mesa|libGLX_mesa|libdril_dri|libgbm|dri_gbm|libvulkan_broadcom)[^ ]*' /proc/$g/maps | sort -u > "$d/mesa-maps.txt"
  # What the display shows meanwhile (direct scanout of the game, or kwin's composited buffer), and the game window's X geometry.
  "$here/../tests/fbinfo" /dev/dri/card2 20 200 > "$d/fbinfo.txt" 2>&1
  "$KR" --wait env XDG_RUNTIME_DIR="$d/rt" xwininfo -root -tree 2>/dev/null | grep -i -E "godot|command|1920x1080" | head -5 > "$d/xwin.txt" ) &
python3 -I "$here/rusage.py" "$d/game.log" env -u WAYLAND_DISPLAY -u LD_LIBRARY_PATH -u LIBGL_DRIVERS_PATH -u GBM_BACKENDS_PATH \
  -u __EGL_VENDOR_LIBRARY_FILENAMES -u __GLX_VENDOR_LIBRARY_NAME -u VK_DRIVER_FILES -u VK_ICD_FILENAMES -u V3D_DEBUG \
  HOME="$d/home" GODOT_BAR_QUALITY=pi4 GODOT_COMMAND_QUALITY=pi4 COMMAND_GL_SAY=1 COMMAND_WEAK_LOOK_SAY=1 PI_ADD=pi_add.gd PI_DO=nosel \
  "${disp[@]}" ${PIGAME_ENV:-} \
  ${PIGAME_WRAP:-} timeout --foreground 300 "${gs[@]}" env "${drv[@]}" "$GODOT" --display-driver x11 --audio-driver Dummy ${PIGAME_RM---rendering-method gl_compatibility} ${PIGAME_RD:-}--render-thread separate \
  --resolution 1920x1080 --path godot --script res://sim_native/pi_bench4.gd -- --client deck --battle 60 --distance 6000 --warmup 120 --frames 300 --size 1920x1080 ${PIGAME_ARGS:-} \
  > "$d/rusage.txt"
g1=$(gs)
echo "end $(date -u +%T) cma_kB=$(awk '/^CmaFree/{print $2}' /proc/meminfo) kwin_dmabufs=$(kdmabuf) temp=$(temp)C cpu_khz=$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq)" >> "$d/summary.txt"
echo "gpu_stats0 $g0" >> "$d/summary.txt"; echo "gpu_stats1 $g1" >> "$d/summary.txt"
cat "$d/rusage.txt" >> "$d/summary.txt"
grep -m3 -E "^OpenGL API|^Vulkan API|^Vulkan [0-9]|Forward|Mobile|Compatibility|renderer" "$d/game.log" >> "$d/summary.txt"
echo "first_errors" >> "$d/summary.txt"; grep -m8 -iE "error|fatal|incomplete|crash|signal|abort" "$d/game.log" | cut -c1-300 >> "$d/summary.txt"
wait
echo "scanout $(awk '{print $5, $6, $7, $8}' "$d/fbinfo.txt" 2>/dev/null | sort | uniq -c | tr '\n' ';') xwin=$(head -2 "$d/xwin.txt" | tr '\n' ' ' | cut -c1-160)" >> "$d/summary.txt"
r1=$(resets); echo "v3d_resets_during=$((r1 - r0))" >> "$d/summary.txt"
[ "$r1" -gt "$r0" ] && { echo "PIGAME_RESET $((r1 - r0)) V3D reset(s) during $tag: stopping"; touch "$out/STOP"; }
echo "mesa_maps $(tr '\n' ' ' < "$d/mesa-maps.txt" 2>/dev/null) foreign=$(grep -vc "^$P/" "$d/mesa-maps.txt" 2>/dev/null)" >> "$d/summary.txt"
grep -E "^NATIVE_BATTLE_BENCH (window|SLOW)|^NATIVE_BATTLE_BENCH_SLOW" "$d/game.log" | cut -c1-400 >> "$d/summary.txt"
python3 -I "$here/gpubusy.py" "$g0" "$g1" >> "$d/summary.txt"
cat "$d/summary.txt"

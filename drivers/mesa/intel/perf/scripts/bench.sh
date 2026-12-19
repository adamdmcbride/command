#!/bin/bash
# One driver pass of the Iris 5100 driver benchmark, under the shared GPU lock and cooling request.
# usage: bench.sh <outdir> <driver: stock|cf|/abs/install> <suite: gl|vk|glon|vkon|all|...>
# Writes <outdir>/<scene>.{out,smp,mh} and a summary line per scene to <outdir>/summary.tsv.
set -uo pipefail; umask 022; ulimit -c 0
OUT=$1; DRV=$2; SUITE=$3
S=$(cd "$(dirname "$0")" && pwd); . "$S/drv-env.sh"
G=$HOME/claude-intel-perf/dl/glmark2/usr; GD=$G/share/glmark2
W=${BENCH_SIZE:-1280x720}; DUR=${BENCH_DUR:-6}
mkdir -p "$OUT"
# R-0684: every run shows on the MacBook's own screen, in the live Hyprland session; timing runs uncapped, vsync off.
. "$S/desk-env.sh"; desk_env || exit 46; echo "DESK=$DESK WAYLAND_DISPLAY=$WAYLAND_DISPLAY" > "$OUT/desk.txt"
SHOW=${SHOW:-1}
pkg=; for z in /sys/class/thermal/thermal_zone*; do [ "$(cat $z/type)" = x86_pkg_temp ] && pkg=$z/temp; done
C=/sys/class/drm/card0
GL_SCENES=("build:use-vbo=true" "texture:texture-filter=linear-mipmap-linear" "shading:shading=phong" "bump:bump-render=normals" "effect2d:kernel=0,1,0;1,-4,1;0,1,0;" "pulsar:quads=5:texture=false:light=false" "desktop:blur-radius=5:effect=blur:passes=1:separable=true:windows=4" "buffer:columns=200:interleave=false:update-dispersion=0.9:update-fraction=0.5:update-method=map" "ideas:speed=duration" "jellyfish" "terrain" "shadow" "refract" "conditionals:fragment-steps=5:vertex-steps=0" "function:fragment-complexity=low:fragment-steps=5" "loop:fragment-steps=5:fragment-uniform=false:vertex-steps=5")
[ -n "${GL_SCENES_FILE:-}" ] && mapfile -t GL_SCENES < "$GL_SCENES_FILE"
VK_SCENES=("vertex" "texture" "shading:shading=phong" "effect2d:kernel=edge" "desktop" "cube" "clear")
[ -n "${VK_SCENES_FILE:-}" ] && mapfile -t VK_SCENES < "$VK_SCENES_FILE"

# sampler: t_ms cur act rc6_ms temp_mC ; builtins only (no fork per sample)
sampler() { local f=$1 t c a r p; exec 3>"$f"; while :; do
  read -r c < $C/gt_cur_freq_mhz; read -r a < $C/gt_act_freq_mhz; read -r r < $C/gt/gt0/rc6_residency_ms; read -r p < $pkg
  printf '%s %s %s %s %s\n' "${EPOCHREALTIME/./}" "$c" "$a" "$r" "$p" >&3; sleep 0.1; done; }

# guard: pause the benchmark at 95 C, resume at 88 C, kill it at 98 C; records events
guard() { local pid=$1 f=$2 t paused=0; while kill -0 "$pid" 2>/dev/null; do read -r t < $pkg
  if [ "$t" -ge 98000 ]; then kill -KILL -- "-$pid"; echo "ABORT $t ${EPOCHREALTIME}" >>"$f"; return; fi
  if [ $paused = 0 ] && [ "$t" -ge 95000 ]; then kill -STOP -- "-$pid"; paused=1; echo "PAUSE $t ${EPOCHREALTIME}" >>"$f"; fi
  if [ $paused = 1 ] && [ "$t" -le 88000 ]; then kill -CONT -- "-$pid"; paused=0; echo "RESUME $t ${EPOCHREALTIME}" >>"$f"; fi
  sleep 0.5; done; }

run_one() { # name, cmd...
  local n=$1; shift; local smp="$OUT/$n.smp" ev="$OUT/$n.ev"; : >"$ev"
  local thr0; read -r thr0 < /sys/devices/system/cpu/cpu0/thermal_throttle/package_throttle_count
  local tp=; if [ "${SHOW_TERM:-0}" = 1 ]; then : >"$OUT/$n.out"   # nothing drawn: a terminal on the screen shows the run
    konsole --separate --nofork --hide-menubar -p tabtitle="claude-intel-perf $n" -e tail -n 40 -f "$OUT/$n.out" >/dev/null 2>&1 & tp=$!; fi
  sampler "$smp" & local sp=$!
  # own process group so the guard can stop/kill the benchmark and its children; bash 'times' gives child CPU
  setsid bash -c 's=$EPOCHREALTIME; "$@"; rc=$?; e=$EPOCHREALTIME; echo; echo "TIME $e $s"; times; exit $rc' _ "$@" >"$OUT/$n.out" 2>&1 & local bp=$!
  guard $bp "$ev" & local gp=$!
  wait $bp; local rc=$?; kill $sp 2>/dev/null; wait $gp 2>/dev/null; wait $sp 2>/dev/null
  [ -n "$tp" ] && { sleep 2; kill $tp 2>/dev/null; wait $tp 2>/dev/null; }
  local thr1; read -r thr1 < /sys/devices/system/cpu/cpu0/thermal_throttle/package_throttle_count
  echo "RC $rc THROTTLE $((thr1-thr0))" >>"$OUT/$n.out"
}

# Cool outside the lock, take it, and if another job heated the chip meanwhile, give it back and cool again.
# Timing suites start cool so runs compare; correctness and profile suites only need the 95/98 C guard.
case $SUITE in *cts*|*prof*) COOL=${COOL_MC:-90000}; LMAX=${LOCK_MAX_MC:-90000} ;; *) COOL=${COOL_MC:-55000}; LMAX=${LOCK_MAX_MC:-65000} ;; esac
case $SUITE in *cpu*|*ovh*|*cts*|*prof*) export SHOW_TERM=${SHOW_TERM:-1} ;; esac
case $SUITE in *game*) exec 8</run/command-cooling.request; flock -s -w 60 8 || echo "WARN no cooling request" ;; esac
exec 9<"$HOME/command-hardware-test/iris16/run.lock"; got=0
for try in $(seq 1 30); do
  for i in $(seq 1 300); do [ "$(cat $pkg)" -le $COOL ] && break; sleep 2; done
  # Yield: flock is not FIFO, so do not join while other lanes already wait for run.lock (up to YIELD_MAX s).
  li=$(stat -c %i "$HOME/command-hardware-test/iris16/run.lock")
  for y in $(seq 1 $(( ${YIELD_MAX:-7200} / 15 ))); do grep -q -- "-> FLOCK .*:$li " /proc/locks || break; sleep 15; done
  flock -w 3600 9 || { echo "BENCH_FAIL lock"; exit 44; }
  [ "$(cat $pkg)" -le $LMAX ] && { got=1; break; }
  flock -u 9; sleep 15
done
[ $got = 1 ] || { echo "BENCH_FAIL hot after 30 tries"; exit 45; }
echo "LOCK try=$try temp=$(cat $pkg)" > "$OUT/lock.txt"
case $SUITE in *game*) ;; *) exec 8</run/command-cooling.request; flock -s -w 60 8 || echo "WARN no cooling request" ;; esac
drv_env "$DRV" || exit 2
env | grep -E '^(LD_LIBRARY_PATH|LIBGL|__EGL|VK_DRIVER)' > "$OUT/env.txt"
# The driver under test, as VAR=value words, to hand to the game alone inside Gamescope.
DRV_ENV=(); for v in LD_LIBRARY_PATH LIBGL_DRIVERS_PATH GBM_BACKENDS_PATH __EGL_VENDOR_LIBRARY_FILENAMES VK_DRIVER_FILES VK_ICD_FILENAMES; do
  [ -n "${!v:-}" ] && DRV_ENV+=("$v=${!v}"); done
while IFS='=' read -r k _; do case $k in INTEL_*|MESA_*|ANV_*|HASVK_*) DRV_ENV+=("$k=${!k}") ;; esac; done < <(env)
safe() { echo "$1" | tr ':=,;/ ' '______' | cut -c1-60; }
case $SUITE in *gl*|all)
  i=0; for sc in "${GL_SCENES[@]}"; do i=$((i+1)); n=gl$(printf %02d $i)-$(safe "${sc%%:*}")
    if [ "$SHOW" = 1 ]; then run_one "s$n" "$G/bin/glmark2-wayland" --data-path "$GD" -s "$W" --swap-mode immediate --results fps:cpu -b "$sc:duration=$DUR"
    else run_one "$n" "$G/bin/glmark2-wayland" --data-path "$GD" --off-screen -s "$W" --results fps:cpu -b "$sc:duration=$DUR"; fi; done ;; esac
case $SUITE in *vk*|all)
  i=0; for sc in "${VK_SCENES[@]}"; do i=$((i+1)); n=vk$(printf %02d $i)-$(safe "${sc%%:*}")
    if [ "$SHOW" = 1 ]; then run_one "s$n" vkmark --winsys wayland -p immediate -s "$W" -b "$sc:duration=$DUR"
    else run_one "$n" vkmark --winsys headless -s "$W" -b "$sc:duration=$DUR"; fi; done ;; esac
case $SUITE in *on*|all)
  # on-screen (Hyprland, presentation included), uncapped; per-frame present times from tools/framelog
  FL=$HOME/claude-intel-perf/tools
  for sc in ${ON_GL:-terrain refract jellyfish}; do FRAMELOG=$OUT/on-gl-$sc.frames FRAMELOG_GL=1 LD_PRELOAD=$FL/libframelog.so \
      run_one "on-gl-$sc" "$G/bin/glmark2-wayland" --data-path "$GD" -s "$W" -b "$sc:duration=$DUR"; done
  for sc in ${ON_VK:-shading cube effect2d}; do FRAMELOG=$OUT/on-vk-$sc.frames VK_LAYER_PATH=$FL VK_INSTANCE_LAYERS=VK_LAYER_COMMAND_framelog \
      run_one "on-vk-$sc" vkmark --winsys wayland -p immediate -s "$W" -b "$sc:duration=$DUR"; done ;;
esac
case $SUITE in *paced*)
  # 60 Hz vsync (FIFO): does RPS hold the clock high enough to make every frame?
  FL=$HOME/claude-intel-perf/tools
  for sc in ${PACED_GL:-terrain refract jellyfish}; do FRAMELOG=$OUT/pc-gl-$sc.frames FRAMELOG_GL=1 LD_PRELOAD=$FL/libframelog.so \
      run_one "pc-gl-$sc" "$G/bin/glmark2-wayland" --data-path "$GD" -s "$W" --swap-mode fifo -b "$sc:duration=$DUR"; done
  for sc in ${PACED_VK:-shading cube effect2d}; do FRAMELOG=$OUT/pc-vk-$sc.frames VK_LAYER_PATH=$FL VK_INSTANCE_LAYERS=VK_LAYER_COMMAND_framelog \
      run_one "pc-vk-$sc" vkmark --winsys wayland -p fifo -s "$W" -b "$sc:duration=$DUR"; done ;; esac
case $SUITE in *ovh*)
  # HasVK CPU-cost bisect: selected vkoverhead tests (VKO_TESTS), VKO_DUR s each
  run_one "ovh-vkoverhead" bash "$HOME/claude-intel-perf/scripts/vko.sh" 0 0 ;; esac
case $SUITE in *clk*)
  # RPS check: the same 60 Hz scene alone, then beside a light and a heavy offscreen GPU load.
  # The load runs inside the guarded process group, so the 95/98 C guard pauses or kills it too.
  FL=$HOME/claude-intel-perf/tools; GM="$G/bin/glmark2-wayland --data-path $GD"
  for sc in ${CLK_SCENES:-build shading jellyfish}; do
    for mode in alone light heavy; do
      case $mode in alone) bgc="sleep 600" ;; light) bgc="$GM --off-screen -s 64x64 -b effect2d:duration=600" ;;
        heavy) bgc="$GM --off-screen -s 320x180 -b terrain:duration=600" ;; esac
      FRAMELOG=$OUT/ck-$sc-$mode.frames FRAMELOG_GL=1 run_one "ck-$sc-$mode" bash -c \
        '( unset LD_PRELOAD FRAMELOG; while :; do $0 >/dev/null 2>&1 || break; done ) & b=$!; sleep 1
         LD_PRELOAD=$1 '"$GM"' -s $2 --swap-mode fifo -b $3:duration=$4; r=$?; kill -STOP $b; pkill -P $b; kill -KILL $b; wait $b 2>/dev/null; exit $r' \
        "$bgc" "$FL/libframelog.so" "$W" "$sc" "$DUR"
    done; done ;; esac
case $SUITE in *game*)
  # Command's battle benchmark (pi_bench4.gd, as on the Pi) on a private read-only copy of the project,
  # driver per GAME_MODES (hasvk, crocus). Throwaway HOME.
  GD4=${GODOT_BIN:-$HOME/claude-intel-perf/dl/godot48/Godot_v4.8-stable_linux.x86_64}; P=$HOME/claude-intel-perf/command
  for mode in ${GAME_MODES:-hasvk crocus}; do
    # R-0681: one adaptive graph, no renderer menu. hasvk = the project's default path, nothing forced (Vulkan);
    # crocus = the same game on the GL driver (Godot needs its GL path for that).
    case $mode in hasvk) rm_=() ;; crocus) rm_=(--rendering-driver opengl3 --rendering-method gl_compatibility) ;; esac
    # R-0686: game runs go through Gamescope, nested in the live desktop (fullscreen on the real screen), frame
    # limiter off, immediate flips; Godot is an X11 client of Gamescope's Xwayland. GAME_LAUNCH=direct skips it.
    if [ "${GAME_LAUNCH:-gamescope}" = gamescope ]; then
      # Gamescope composites on the desktop's own driver (SYS_GFX); only the game inside gets the driver under test.
      GS=(env -u LD_LIBRARY_PATH -u LIBGL_DRIVERS_PATH -u GBM_BACKENDS_PATH -u __EGL_VENDOR_LIBRARY_FILENAMES -u VK_DRIVER_FILES -u VK_ICD_FILENAMES
          "${SYS_GFX[@]}" gamescope --backend wayland -W ${W%x*} -H ${W#*x} -w ${W%x*} -h ${W#*x} -f --immediate-flips --framerate-limit 0 --
          env "${DRV_ENV[@]}"); GDISP=x11
    else GS=(); GDISP=wayland; fi
    { echo "LAUNCH=${GAME_LAUNCH:-gamescope} $(gamescope --version 2>&1 | grep -o 'version [0-9.]*')"; echo "gamescope_env ${SYS_GFX[*]}"; echo "game_env ${DRV_ENV[*]}"; } > "$OUT/launch-$mode.txt"
    th=$OUT/home-$mode; rm -rf "$th"; mkdir -p "$th"
    (cd "$P" && run_one "game-$mode" env -u DISPLAY HOME="$th" bash -c '"$@" 2>&1 | while IFS= read -r l; do printf "%s %s\n" "$EPOCHREALTIME" "$l"; done' _ timeout --foreground ${GAME_TIMEOUT:-900} \
      "${GS[@]}" "$GD4" --display-driver $GDISP --audio-driver Dummy --disable-vsync --max-fps 0 "${rm_[@]}" --resolution "$W" --path godot --script res://sim_native/pi_bench4.gd \
      -- --client deck --battle ${BATTLE:-60} --distance ${GAME_DIST:-6000} --warmup ${GAME_WARMUP:-120} --frames ${GAME_FRAMES:-300} --size "$W")
    rm -rf "$th"
  done ;; esac
case $SUITE in *cpu*)
  # driver CPU cost per draw (GPU idle): tools/drawcost, then a user-space profile of the mixed case
  run_one "cpu-drawcost" "$HOME/claude-intel-perf/tools/drawcost" ${DRAWS:-20000}
  # Vulkan CPU overhead (zmike/vkoverhead, MIT): draw and submit tests, 1 s each
  run_one "cpu-vkoverhead" bash "$HOME/claude-intel-perf/scripts/vko.sh" 0 ${VKO_LAST:-119}
  [ -n "${PROFILE:-}" ] && perf record -q -e cycles:u -F 2000 -g -o "$OUT/drawcost.perf" -- "$HOME/claude-intel-perf/tools/drawcost" ${DRAWS:-20000} > /dev/null 2>&1 ;;
esac
case $SUITE in *cts*)
  # Khronos GL/GLES CTS (copied glcts + data), case list in CTS_LIST; results in <outdir>/cts-<list>.qpa
  CT=$HOME/claude-intel-perf/cts; L=${CTS_LIST:?CTS_LIST}; ln=$(basename "$L" .txt)
  run_one "cts-$ln" bash -c "cd $CT && exec ./glcts --deqp-visibility=hidden --deqp-gl-config-name=rgba8888d24s8 \
    --deqp-surface-type=fbo --deqp-surface-width=64 --deqp-surface-height=64 --deqp-base-seed=1 --deqp-log-images=disable \
    --deqp-log-shader-sources=disable --deqp-archive-dir=$CT/data --deqp-caselist-file=$L --deqp-log-filename=$OUT/cts-$ln.qpa" ;;
esac
case $SUITE in *prof*)
  # sampled CPU profile per drawcost case (tools/sprof, no root needed)
  for c in ${PROF_CASES:-texture blend program mixed uniform vbo}; do
    run_one "prof-$c" env SPROF="$OUT/$c.sprof" SPROF_US=100 LD_PRELOAD="$HOME/claude-intel-perf/tools/libsprof.so" \
      "$HOME/claude-intel-perf/tools/drawcost" ${DRAWS:-100000} $c
  done
  for t in ${PROF_VKO:-}; do
    run_one "prof-vko-$t" env SPROF="$OUT/vko-$t.sprof" SPROF_US=100 LD_PRELOAD="$HOME/claude-intel-perf/tools/libsprof.so" \
      bash -c "cd $HOME/claude-intel-perf/tools/vkoverhead && exec ./b64/vkoverhead -test $t -duration 3 -nocolor"
  done ;;
esac
flock -u 9; echo "BENCH_DONE $OUT"

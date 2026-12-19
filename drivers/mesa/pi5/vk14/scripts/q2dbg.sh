#!/bin/bash
# Pi: where Quake II RTX frame time goes on kit $1, in ray-query and ray-pipeline modes.
# Per mode: wait until shader compiles settle, then over a 20 s window take DRM fdinfo engine busy %,
# per-thread CPU %, the game's own GPU profiler overlay (screenshot, per-pass ms) with scr_fps, and a 10 s perf profile.
# Window 1280x720, render at viewsize 50 (640x360). Run under ~/claude-gpu.lock with command-fan-max; plasmashell checked.
# R-0684/R-0686: the game runs under Gamescope nested in the live KDE session on the Pi's screen (session
# socket /run/command-kde/kde02 as an absolute path), uncapped: Gamescope's frame limiter off, immediate flips, game vsync off.
# Gamescope uses the system driver; only the game gets this kit (VK_DRIVER_FILES inside the nested command).
# Gamescope keeps V3D_DEBUG=disable_tfu as the Gaming Mode harness does, until the TFU repro (reset slot 3) is done; the game is not affected.
# Timings from this script are keyed "gamescope" (Q2DBG lines say so).
set -u
K=${1:?kit}; MODES=${2:-query pipeline}; case $MODES in [0-9]*) MODES="query pipeline";; esac; R=/var/tmp/claude-rt; G=$R/game; C=$HOME/claude-vk14/q2cache-$K
O=$HOME/claude-vk14/q2dbg-$K; rm -rf $O; mkdir -p $O $C
r0=$(dmesg | grep -c "Resetting GPU")
eng() { for f in /proc/$1/fdinfo/*; do grep -q "drm-driver:.*v3d" $f 2>/dev/null && grep -E "^drm-engine-" $f; done | awk '{s[$1]+=$2} END{for(k in s) print k, s[k]}' | sort; }
thr() { for d in /proc/$1/task/*; do s=$(sed 's/^.*) //' $d/stat); echo "$(basename $d) $(tr ' ' _ < $d/comm) $(echo $s | cut -d' ' -f12,13)"; done; }
for M in $MODES; do
  pgrep -x plasmashell >/dev/null || { echo "Q2DBG $M plasmashell not running: stopped"; break; }
  H=$HOME/claude-vk14/q2home-$K-$M; rm -rf $H; mkdir -p $H; F=$O/$M.fifo; mkfifo $F
  # clients only connect to KDE: Gamescope gets a private XDG_RUNTIME_DIR and reaches kwin through the absolute
  # WAYLAND_DISPLAY path, so nothing is ever created in or removed from the session's runtime dir
  KW=/run/command-kde/kde02; [ -S $KW ] || { echo "Q2DBG $M no KDE socket $KW: stopped"; break; }
  PR=$O/$M.rt; mkdir -p $PR; chmod 700 $PR
  SESS="XDG_RUNTIME_DIR=$PR WAYLAND_DISPLAY=$KW"
  ( cd $G; exec env -u DISPLAY $SESS timeout -k 5 540 env V3D_DEBUG=disable_tfu gamescope --backend wayland -W 1280 -H 720 -w 1280 -h 720 --framerate-limit 0 --immediate-flips -- \
     env -u V3D_DEBUG HOME=$H XDG_CACHE_HOME=$C VK_DRIVER_FILES=$HOME/claude-vk14/$K/icd.json V3DV_RT=1 SDL_VIDEODRIVER=x11 \
     stdbuf -oL -eL ./q2rtx +set sys_console 1 +set basedir $G +set vid_geometry 1280x720 +set vid_fullscreen 0 +set vid_vsync 0 +set s_enable 0 \
     +set viewsize 50 +set ray_tracing_api $M +set profiler 1 +set profiler_samples 60 +set scr_fps 1 +set developer 1 +set logfile 1 +set logfile_flush 2 \
     +set logfile_name q2dbg +map demo1 < $F ) > $O/$M.game.log 2>&1 &
  exec 3>$F; sleep 3; P=$(pgrep -n -f "^./q2rtx"); t0=$(date +%s); last=""; same=0
  # settle: the shader cache stays the same size for 30 s after at least 45 s (at most 330 s)
  while kill -0 $P 2>/dev/null; do
    el=$(( $(date +%s) - t0 )); sz=$(du -s $C | cut -f1)
    [ "$sz" = "$last" ] && same=$((same+5)) || same=0; last=$sz
    { [ $el -ge 45 ] && [ $same -ge 30 ]; } || [ $el -ge 330 ] && break; sleep 5
  done
  kill -0 $P 2>/dev/null || { echo "Q2DBG $M exited early at $(( $(date +%s) - t0 )) s"; exec 3>&-; tail -20 $O/$M.game.log; continue; }
  echo "Q2DBG gamescope $M settled at $(( $(date +%s) - t0 )) s, cache ${last} KB"
  eng $P > $O/$M.eng0; thr $P > $O/$M.thr0; w0=$(date +%s.%N); sleep 20; eng $P > $O/$M.eng1; thr $P > $O/$M.thr1; w1=$(date +%s.%N)
  W=$(echo "$w1 - $w0" | bc)
  echo "Q2DBG $M window ${W}s, GPU engine busy:"; join $O/$M.eng0 $O/$M.eng1 | awk -v w=$W '{printf "  %s %.1f%%\n", $1, ($3-$2)/(w*1e9)*100}'
  echo "Q2DBG $M CPU per thread (top):"; join <(sort $O/$M.thr0) <(sort $O/$M.thr1) | awk -v w=$W '{u=($5-$3)/(w*100)*100; s=($6-$4)/(w*100)*100; if(u+s>0.5) printf "  %6.1f%% (user %.1f sys %.1f) %s %s\n", u+s,u,s,$2,$1}' | sort -rn | head -8
  echo "screenshot" >&3; sleep 4
  timeout 25 perf record -F 199 -g -p $P -o $O/$M.perf.data -- sleep 10 >/dev/null 2>&1
  echo "screenshot" >&3; sleep 4; echo "quit" >&3; exec 3>&-
  for i in $(seq 20); do kill -0 $P 2>/dev/null || break; sleep 1; done; kill -0 $P 2>/dev/null && { echo "Q2DBG $M still running after quit; TERM"; kill $P; sleep 3; }
  perf report -i $O/$M.perf.data --no-children --stdio --sort dso,symbol 2>/dev/null | grep -E "^ +[0-9]" | head -20 | cut -c1-150 | sed 's/^/  /' > $O/$M.perf.txt
  echo "Q2DBG $M perf top:"; cat $O/$M.perf.txt
  cp $H/.local/share/quake2rtx/baseq2/screenshots/*.png $O/ 2>/dev/null && for s in $H/.local/share/quake2rtx/baseq2/screenshots/*; do mv $O/$(basename $s) $O/$M-$(basename $s); done
  ls $O/$M-*.png 2>/dev/null | sed 's/^/  shot /'
  grep -iE "error|fail|lost|warning" $H/.local/share/quake2rtx/baseq2/logs/q2dbg.log 2>/dev/null | sort | uniq -c | head -8
done
echo "Q2DBG done resets=$(( $(dmesg | grep -c 'Resetting GPU') - r0 )) plasmashell=$(pgrep -x plasmashell >/dev/null && echo yes || echo NO)"

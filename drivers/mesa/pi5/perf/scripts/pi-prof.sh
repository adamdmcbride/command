#!/bin/bash
# Pi: untimed profiling runs of the Command battle benchmark on one prefix, in ONE GPU-lock hold:
#   1. MESA_SHADER_CAPTURE_PATH capture of every GL program the game links (for offline shader-db on the M5)
#   2-5. V3D performance counters through GALLIUM_HUD (hidden, dumped to files), 8 counters a run.
#   pi-prof.sh PREFIX OUT [steps]     steps: any of "cap pix perf A B C D" (default all); pix: --ab base --still 1 pictures
# Run as: flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 pi-prof.sh ...
set -u
here=$(dirname "$(readlink -f "$0")"); P=$1; out=$2; shift 2; mkdir -p "$out"; out=$(cd "$out" && pwd)
A=cycle-count+QPU-total-idle-clk-cycles+QPU-total-active-clk-cycles-vertex-coord-shading+QPU-total-active-clk-cycles-fragment-shading+QPU-total-clk-cycles-executing-valid-instr+QPU-total-clk-cycles-waiting-TMU+QPU-total-clk-cycles-waiting-scoreboard+QPU-total-clk-cycles-waiting-varyings
B=cycle-count+CLE-bin-thread-active-cycles+CLE-render-thread-active-cycles+TMU-active-cycles+TMU-stalled-cycles+TMU-total-text-quads-access+TMU-total-text-cache-miss+L2T-total-cache-miss
C=cycle-count+core-memory-reads+core-memory-writes+TLB-memory-reads+TLB-memory-writes+PTB-memory-writes+L2T-memory-reads+GMP-memory-reads
D=cycle-count+FEP-valid-quads+FEP-clipped-quads+TLB-quads-passing-z-and-stencil-test+TLB-quads-not-passing-z-and-stencil-test+TLB-quads-written-to-color-buffer+PTB-primitives-binned+VPM-total-clk-cycles-VCD-stalled
for s in ${*:-cap pix perf A B C D}; do
  case $s in
  cap) mkdir -p "$out/capture"; PIGAME_ENV="MESA_SHADER_CAPTURE_PATH=$out/capture MESA_SHADER_CACHE_DISABLE=true" "$here/pi-game.sh" "$P" "$out" cap > "$out/cap.txt" 2>&1
       echo "PROF cap files=$(ls "$out/capture" | wc -l) $(grep -o 'median_ms=[0-9.]*' "$out/cap/summary.txt" | head -1)" ;;
  pix) mkdir -p "$out/pix"; PIGAME_ARGS="--ab base --still 1 --rounds 2 --shots $out/pix/shot" "$here/pi-game.sh" "$P" "$out" pix > "$out/pix.txt" 2>&1
       echo "PROF pix $(cd "$out/pix" && for f in *.png; do printf '%s=%s ' "$f" "$(sha256sum < "$f" | cut -c1-16)"; done)" ;;
  perf) PIGAME_WRAP="perf record -q -F 1999 -e cycles:u -o $out/perf.data --" "$here/pi-game.sh" "$P" "$out" perf > "$out/perf.txt" 2>&1
       echo "PROF perf $(ls -la "$out/perf.data" 2>/dev/null | awk '{print $5}') bytes $(grep -o 'median_ms=[0-9.]*' "$out/perf/summary.txt" | head -1)" ;;
  A|B|C|D) mkdir -p "$out/hud-$s"; PIGAME_ENV="GALLIUM_HUD=${!s} GALLIUM_HUD_VISIBLE=false GALLIUM_HUD_PERIOD=1000 GALLIUM_HUD_DUMP_DIR=$out/hud-$s" \
       "$here/pi-game.sh" "$P" "$out" "hud$s" > "$out/hud$s.txt" 2>&1
       echo "PROF hud$s files=$(ls "$out/hud-$s" | wc -l) $(grep -o 'median_ms=[0-9.]*' "$out/hud$s/summary.txt" | head -1) $(grep -c -i 'hud\|perfmon' "$out/hud$s/game.log") hud-log-lines" ;;
  esac
done | tee "$out/prof.txt"

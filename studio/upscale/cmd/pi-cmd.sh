#!/bin/bash
# Pi 5: time Command's upscaler versions (cmd_upscale.glsl, R-0695) on the system V3DV and the v87 kit.
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 900 ~/claude-cmdup/pi-cmd.sh
# The bench (claude-upnext's pi-bench.sh) runs in a konsole on the KDE screen (R-0684/R-0685).
set -uo pipefail
D=$(cd "$(dirname "$0")" && pwd); cd "$D"; source "$D/common.sh"
T0=$(date +%s); R=$D/runs/$(date +%m%d-%H%M%S); mkdir -p "$R"; OUT=$R/results.txt; : > "$OUT"
say(){ echo "$*" | tee -a "$OUT"; }
z=/sys/class/thermal/thermal_zone0
fan(){ for c in $z/cdev*; do [ -f $c/type ] && [ "$(cat $c/type)" = pwm-fan ] && { printf "%s/%s" "$(cat $c/cur_state)" "$(cat $c/max_state)"; return; }; done; }
[ "$(systemctl is-active docker 2>/dev/null)" = active ] && { say "CMDUP_PI FAIL docker is on"; exit 46; }
sleep 3; f=$(fan); [ "${f%/*}" = "${f#*/}" ] || { say "CMDUP_PI FAIL fan not at maximum ($f)"; exit 47; }
kde_env || { say "CMDUP_PI FAIL KDE is not running: $KDE_WHY"; exit 50; }
say "KDE $KDE_WHY"; say "FAN_BEFORE $(fan) temp_mC=$(cat $z/temp)"
( cd bin && sha256sum -c --quiet ../SPV_SHA256 ) >> "$OUT" 2>&1 || { say "CMDUP_PI FAIL SPIR-V checksums"; exit 48; }
CH=$(grep '^chain ' next.spec.in | cut -d' ' -f2 | tr '\n' ' ')
BE=$(( $(date +%s) + 660 ))
show_term "Command upscaler versions (Pi)" env CHAINS="$CH" bash "$D/pi-bench.sh" "$R" $BE > "$R/konsole.log" 2>&1 || { say "CMDUP_PI FAIL no terminal"; exit 53; }; KP=$TERM_PID
for i in $(seq 1 840); do [ -f "$R/bench.done" ] && break; [ $i = 20 ] && ! kill -0 $KP 2>/dev/null && [ ! -s "$R/bench.txt" ] && break; sleep 1; done
[ -f "$R/bench.done" ] && cat "$R/bench.txt" >> "$OUT" || say "BENCH_NOT_SHOWN $(tail -2 "$R/konsole.log" | tr '\n' ' ')"
kill $KP 2>/dev/null
# graph lines: sep chains the upscale pass (PASS 1), fused chains the whole pass (upscale + post)
grep '^CHAIN' "$OUT" | while read -r _ c tot _ _ _ rest; do d=$(echo "$rest" | sed -nE 's/.*driver=([a-z0-9]+).*/\1/p')
  case $c in sep_*) ms=$(grep -E "^PASS $c 1 .*driver=$d" "$OUT" | sed -E 's/.* ms=([0-9.]+).*/\1/' | head -1); k=upscale ;; *) ms=${tot#total_ms=}; k=upscale_fused ;; esac
  [ -n "$ms" ] && echo "sample $k cmd_${c#*_} gpu=$ms machine=pi5 driver=$d chain=$c"
done | tee "$R/samples.txt" >> "$OUT"
say "FAN_AFTER $(fan) temp_mC=$(cat $z/temp)"
say "CMDUP_PI DONE chains=$(grep -c '^CHAIN' "$OUT") samples=$(wc -l < "$R/samples.txt") hot=$(grep -c '^HOT' "$OUT") elapsed=$(( $(date +%s) - T0 ))s results=$OUT"

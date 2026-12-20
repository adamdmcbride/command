#!/bin/bash
# Iris 5100 upscale-next job (NIS fragment and compute in upchain, bilinear beside it). Started by
# start-iris.sh through systemd-run --user (an SSH logout cannot end it). Takes the Iris run lock
# (fd 9) and the shared cooling request (fd 8), shows the bench in a konsole on the live KDE
# screen, guards 95 C the whole time (stops the job), and puts the GPU clocks back to
# 200/1100 MHz at the end. The work is limited to 19 minutes once the locks are held.
# Results: runs/<time>/results.txt, samples.txt. Last line: UPNEXT_IRIS ...
set -uo pipefail
D=$(cd "$(dirname "$0")" && pwd); cd "$D"; source "$D/common.sh"
export XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}
R=$D/runs/$(date +%m%d-%H%M%S); mkdir -p "$R"; OUT=$R/results.txt; : > "$OUT"
say(){ echo "$*" | tee -a "$OUT"; }
end(){ cat "$R/samples.txt" 2>/dev/null >> "$OUT"; say "UPNEXT_IRIS $* results=$OUT"; }
pkg=$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done | head -1)
[ -n "$pkg" ] || { end "FAIL no x86_pkg_temp"; exit 51; }
card=$(ls -d /sys/class/drm/card*/ 2>/dev/null | while read -r c; do [ -f ${c}gt_min_freq_mhz ] && echo ${c%/}; done | head -1)
clocks(){ [ -n "$card" ] && echo "$(cat $card/gt_min_freq_mhz)/$(cat $card/gt_max_freq_mhz)/$(cat $card/gt_boost_freq_mhz 2>/dev/null) MHz"; }
put(){ echo $2 | sudo -n tee $card/$1 >/dev/null 2>&1 || echo $2 > $card/$1 2>/dev/null; }
restore(){ [ -n "$card" ] || return; put gt_max_freq_mhz 1100; put gt_boost_freq_mhz 1100; put gt_min_freq_mhz 200
	say "CLOCKS_RESTORED $(clocks) (want 200/1100)"; }
m=${HASVK:-$HOME/.local/share/command-os/iris/mesa27-7fb148e3-native-v}
[ -f "$m/hasvk.json" ] || { end "FAIL no private HasVK at $m"; exit 52; }
kde_env || { end "FAIL KDE is not running on the Iris screen: $KDE_WHY"; exit 50; }
say "KDE $KDE_WHY"
exec 9<"$HOME/command-hardware-test/iris16/run.lock"; say "LOCK_WAIT run.lock $(date +%T)"
flock -w ${LOCK_WAIT_S:-10800} 9 || { end "FAIL no run lock in ${LOCK_WAIT_S:-10800}s"; exit 44; }
exec 8</run/command-cooling.request; flock -s -w 1800 8 || { end "FAIL no cooling request lock"; exit 45; }
T0=$(date +%s); say "LOCKS_HELD $(date +%T) clocks $(clocks) pkg_mC=$(cat $pkg/temp)"
kde_env || { end "FAIL KDE went away while waiting: $KDE_WHY"; exit 50; }
( cd bin && sha256sum -c --quiet ../SPV_SHA256 ) >> "$OUT" 2>&1 || { end "FAIL SPIR-V checksums"; exit 48; }
KP=; GW=
trap 'exit 143' TERM INT
trap 'kill $GW 2>/dev/null; [ -n "$KP" ] && kill $KP 2>/dev/null; pkill -f "upchain_next .*sep_" 2>/dev/null; restore' EXIT
# the guard: 95 C anywhere in the job stops it
( while sleep 0.5; do t=$(cat $pkg/temp); [ $t -ge 95000 ] && { echo "HOT_STOP $(date +%T) pkg_mC=$t" >> "$OUT"; pkill -f "upchain_next .*sep_"; kill $$; exit; }; done ) & GW=$!
BE=$((T0 + 1000))
show_term "Command upscale-next (Iris)" bash "$D/iris-bench.sh" "$R" $BE > "$R/konsole.log" 2>&1 || { end "FAIL no konsole or foot to show the bench"; exit 53; }; KP=$TERM_PID
for i in $(seq 1 1130); do [ -f "$R/bench.done" ] && break; [ $i = 20 ] && ! kill -0 $KP 2>/dev/null && [ ! -s "$R/bench.txt" ] && break; sleep 1; done
if [ -f "$R/bench.done" ]; then cat "$R/bench.txt" >> "$OUT"
else say "BENCH_NOT_SHOWN_OR_LATE konsole: $(tail -2 "$R/konsole.log" | tr '\n' ' ')"; cat "$R/bench.txt" >> "$OUT" 2>/dev/null; fi
kill $KP 2>/dev/null; KP=
end "DONE chains=$(grep -c '^CHAIN' "$OUT") skipped=$(grep -c '^SKIP' "$OUT") failed=$(grep -c '^FAILED' "$OUT") hot=$(grep -c 'HOT' "$OUT") elapsed=$(( $(date +%s) - T0 ))s pkg_mC=$(cat $pkg/temp)"

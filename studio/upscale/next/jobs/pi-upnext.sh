#!/bin/bash
# Pi 5 upscale-next job (NIS, Catmull-Rom, edge in upchain; Godot FSR 2 on the v87 kit). Run under
# the GPU lock and the fan rule, by start-pi.sh:
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 ~/claude-upnext/pi-upnext.sh
# Everything shows on the Pi's KDE screen (kde02): upchain in a konsole, Godot in its own window
# (through XWayland, DISPLAY=:0 from the session, as the earlier Pi Godot runs).
# Results: runs/<time>/results.txt (all lines), samples.txt (graph lines). Last line: UPNEXT_PI ...
set -uo pipefail
D=$(cd "$(dirname "$0")" && pwd); cd "$D"; source "$D/common.sh"
T0=$(date +%s); BUDGET=${BUDGET:-1080}              # 18 min of the 19: the rest is for writing up
R=$D/runs/$(date +%m%d-%H%M%S); mkdir -p "$R"; OUT=$R/results.txt; : > "$OUT"
say(){ echo "$*" | tee -a "$OUT"; }
end(){ cat "$R/samples.txt" 2>/dev/null >> "$OUT"; say "UPNEXT_PI $* elapsed=$(( $(date +%s) - T0 ))s results=$OUT"; }
V87=${V87_ICD:-/home/steamos/claude-vk14/v87/icd.json}
G=${GODOT:-$HOME/claude-pi/bin/godot}
z=${THERMAL_ZONE:-/sys/class/thermal/thermal_zone0}   # (THERMAL_ZONE: a stand-in for rehearsals off the Pi)
fan(){ for c in $z/cdev*; do [ -f $c/type ] && [ "$(cat $c/type)" = pwm-fan ] && { printf "%s/%s" "$(cat $c/cur_state)" "$(cat $c/max_state)"; return; }; done; }  # (zone0 links the fan several times)
fan_max(){ local f; f=$(fan); [ -n "$f" ] && [ "${f%/*}" = "${f#*/}" ]; }
# checks first
[ "$(systemctl is-active docker 2>/dev/null)" = active ] && { end "FAIL docker is on (keep Docker off while testing)"; exit 46; }
sleep 3; fan_max || { end "FAIL fan not at maximum ($(fan)) under command-fan-max"; exit 47; }
kde_env || { end "FAIL KDE is not running on the Pi's screen: $KDE_WHY"; exit 50; }
say "KDE $KDE_WHY"
say "FAN_BEFORE $(fan) temp_mC=$(cat $z/temp)"
[ -f "$V87" ] && say "V87 $(sha256sum "$(dirname "$V87")/libvulkan_broadcom.so" | cut -c1-16) $V87" || say "V87 missing $V87"
say "GODOT $("$G" --headless --version 2>/dev/null | tail -1) $G"
( cd bin && sha256sum -c --quiet ../SPV_SHA256 ) >> "$OUT" 2>&1 || { end "FAIL SPIR-V checksums"; exit 48; }
# a fan watch for the whole job: a line if it ever leaves maximum
( while sleep 5; do fan_max || echo "FAN_NOT_MAX $(date +%T) $(fan) temp_mC=$(cat $z/temp)" >> "$OUT"; done ) & FW=$!
KP=
trap 'exit 143' TERM INT
trap 'kill $FW 2>/dev/null; [ -n "$KP" ] && kill $KP 2>/dev/null; pkill -f "upchain_next sep_" 2>/dev/null; true' EXIT

# 1 and 3. Godot's own upscalers: v87 first (FSR 2 needs the clustered Forward+ renderer), the system driver last
godot_run(){ # tag icd|system timeout_s
	local tag=$1 icd=$2 lim=$3 h=$R/godot-$1 E=
	mkdir -p "$h"; [ "$icd" != system ] && E="VK_DRIVER_FILES=$icd"
	for i in $(seq 1 10); do [ "$(cat $z/temp)" -le 60000 ] && break; sleep 2; done
	local s; s=$(cat $z/temp)
	env -u VK_ICD_FILENAMES -u VK_DRIVER_FILES HOME=$h $E timeout -k 5 $lim "$G" --rendering-driver vulkan \
		--rendering-method forward_plus --path "$D/godot" --resolution 960x540 --script res://upscale_cost_next.gd -- --frames 120 \
		--modes native720,bilinear,fsr2,fsr,native > "$h/godot.log" 2>&1 &
	local pid=$!
	while kill -0 $pid 2>/dev/null; do [ "$(cat $z/temp)" -ge 82000 ] && { kill $pid; say "HOT godot $tag at $(cat $z/temp)"; }; sleep 0.3; done
	wait $pid; local rc=$?
	local fell=; grep -q "fallback to the Mobile renderer" "$h/godot.log" && fell=mobile_fallback
	local t="driver=$tag renderer=${fell:-forward_plus} start_mc=$s end_mc=$(cat $z/temp) fan=$(fan) rc=$rc"
	local f; f=$(ls "$h"/.local/share/godot/app_userdata/*/upscale_cost.txt 2>/dev/null | head -1)
	{ [ -n "$f" ] && cat "$f" || grep UPSCALE_COST "$h/godot.log"; } | sed "s|\$| $t|" | tee -a "$OUT"
	grep -E "^(Vulkan|WARNING: Platform)" "$h/godot.log" | head -3 | sed "s|^|godot $tag: |" >> "$OUT"
	[ $rc = 0 ] || grep -iE "error|fail" "$h/godot.log" | sort | uniq -c | sort -rn | head -4 | sed "s|^|godot $tag: |" >> "$OUT"
	cp "$h"/.local/share/godot/app_userdata/*/upscale_cost_window.png "$R/godot-$tag-window.png" 2>/dev/null
	# graph lines: the upscaler's cost over drawing 720p and showing it as is (native720)
	if [ -z "$fell" ] && [ -n "$f" ]; then
		local base; base=$(grep -E "^UPSCALE_COST native720 " "$f" | sed -E 's/.*gpu_ms=([0-9.]+).*/\1/')
		[ -n "$base" ] && grep -E "^UPSCALE_COST (bilinear|fsr2|fsr) " "$f" | while read -r _ m g p10 p90 _; do
			local name=$m; [ $m = fsr ] && name=fsr1; [ $m = bilinear ] && name=bilinear_godot
			awk -v n=$name -v g=${g#gpu_ms=} -v b=$base -v lo=${p10#p10=} -v hi=${p90#p90=} -v d=$tag \
				'BEGIN{printf "sample upscale %s gpu=%.3f noise=%.3f machine=pi5 driver=%s source=godot frame_ms=%.3f native720_ms=%.3f\n", n, g-b, (hi-lo)/2, d, g, b}'
		done | tee -a "$R/samples.txt"
	elif [ -n "$fell" ]; then say "godot $tag: fell back to Mobile, so no FSR 2 here; no graph lines"; fi
}
left=$((BUDGET - ($(date +%s) - T0)))
if [ $left -ge 200 ]; then godot_run v87 "$V87" 300; else say "SKIPPED godot v87: ${left}s left"; fi
# 2. upchain in a visible terminal; it starts no chain after END (a chain takes at most 150 s)
left=$((BUDGET - ($(date +%s) - T0))); BE=$(( $(date +%s) + (left > 840 ? 600 : left - 240) ))
show_term "Command upscale-next (Pi)" bash "$D/pi-bench.sh" "$R" $BE > "$R/konsole.log" 2>&1 || { end "FAIL no konsole or foot to show the bench"; exit 53; }; KP=$TERM_PID
for i in $(seq 1 $(( BE - $(date +%s) + 180 ))); do [ -f "$R/bench.done" ] && break; [ $i = 20 ] && ! kill -0 $KP 2>/dev/null && [ ! -s "$R/bench.txt" ] && break; sleep 1; done
if [ -f "$R/bench.done" ]; then cat "$R/bench.txt" >> "$OUT"
else say "BENCH_NOT_SHOWN konsole did not run the bench ($(tail -2 "$R/konsole.log" | tr '\n' ' '))"; fi
kill $KP 2>/dev/null; KP=

left=$((BUDGET - ($(date +%s) - T0)))
if [ $left -ge 200 ]; then godot_run system system $(( left > 300 ? 240 : left - 60 )); else say "SKIPPED godot system: ${left}s left"; fi
say "FAN_AFTER $(fan) temp_mC=$(cat $z/temp)"
end "DONE chains=$(grep -c '^CHAIN' "$OUT") godot_lines=$(grep -c 'UPSCALE_COST .*gpu_ms' "$OUT") samples=$(wc -l < "$R/samples.txt" 2>/dev/null || echo 0) hot=$(grep -c '^HOT' "$OUT") fan_not_max=$(grep -c FAN_NOT_MAX "$OUT")"

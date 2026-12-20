#!/bin/bash
# The Pi's windowless upchain part, run by pi-upnext.sh inside a konsole on the KDE screen.
#   pi-bench.sh RUN_DIR DEADLINE_EPOCH
# Each chain once per driver (system V3DV, then the v87 kit), one process each, cooled to 60 C
# first (at most 20 s), stopped at 82 C. Writes RUN_DIR/bench.txt and RUN_DIR/bench.done.
set -uo pipefail
D=$(cd "$(dirname "$0")" && pwd); R=$1; END=$2; cd "$D"; source "$D/common.sh"
V87=${V87_ICD:-/home/steamos/claude-vk14/v87/icd.json}
z=${THERMAL_ZONE:-/sys/class/thermal/thermal_zone0}   # (THERMAL_ZONE: a stand-in for rehearsals off the Pi)
fan(){ for c in $z/cdev*; do [ -f $c/type ] && [ "$(cat $c/type)" = pwm-fan ] && { printf "%s/%s" "$(cat $c/cur_state)" "$(cat $c/max_state)"; return; }; done; }  # (zone0 links the fan several times)
OUT=$R/bench.txt; : > "$OUT"
trap 'echo "BENCH_END $(date +%T)" >> "$OUT"; touch "$R/bench.done"' EXIT
CHAINS=${CHAINS:-sep_bilinear_f sep_catmull_f sep_edge_f sep_nis_f sep_nis_gather_f sep_bilinear_c sep_catmull_c sep_edge_c sep_nis_px_c sep_nis_cs sep_nis_cs16 sep_nis_cs_half}
W=$R/work; mkdir -p "$W"; for f in bin/*.spv bin/*.rgba16f bin/nis_push.txt next.spec.in; do ln -sf "$D/$f" "$W/"; done
ln -sf "$D/in720.rgba" "$W/in720.rgba"; ln -sf "$D/bin/upchain_next" "$W/upchain_next"
cd "$W"
echo "upscale-next on the Pi 5: $(echo $CHAINS | wc -w) chains x system + v87, until $(date -d @$END +%T)"
hot=0; n=0
# checkerboard prototype first (short): columns, both history filters, vs its own bilinear pass
if [ -x "$D/bin/vk_resolve" ]; then
	for drv in system v87; do
		for i in $(seq 1 10); do [ "$(cat $z/temp)" -le 60000 ] && break; sleep 2; done
		s=$(cat $z/temp); h=$(mktemp -d); E=; [ $drv = v87 ] && E="VK_DRIVER_FILES=$V87"
		echo "checkerboard prototype, $drv driver"
		env -u VK_ICD_FILENAMES -u VK_DRIVER_FILES HOME=$h MESA_SHADER_CACHE_DISABLE=true CB_TIME_PATTERN=1 $E \
			timeout -k 5 ${CB_TIMEOUT:-150} "$D/bin/vk_resolve" "$D/bin/cb" ${CB_PASSES:-60} > "cb.$drv.log" 2>&1 &
		pid=$!
		while kill -0 $pid 2>/dev/null; do
			[ "$(cat $z/temp)" -ge 82000 ] && { kill $pid; hot=$((hot + 1)); echo "HOT checkerboard $drv killed at $(cat $z/temp)" | tee -a "$OUT"; }
			sleep 0.2
		done
		wait $pid; rc=$?; rm -rf "$h"
		sed "s|^|CB |; s|\$| driver=$drv start_mc=$s end_mc=$(cat $z/temp) fan=$(fan) rc=$rc|" "cb.$drv.log" | tee -a "$OUT"
		cb_samples "cb.$drv.log" pi5 $drv | tee -a "$R/samples.txt"
	done
else echo "CB_NOT_BUILT $(tail -2 "$D/bin/vk_resolve.build.log" 2>/dev/null | tr '\n' ' ')" | tee -a "$OUT"; fi
for c in $CHAINS; do
	for drv in system v87; do
		[ "$(date +%s)" -lt $((END - 20)) ] || { echo "TIME_UP before $c $drv" | tee -a "$OUT"; break 2; }
		for i in $(seq 1 10); do [ "$(cat $z/temp)" -le 60000 ] && break; sleep 2; done
		s=$(cat $z/temp); f0=$(fan); spec_for "$c" "$c.spec"
		h=$(mktemp -d)
		E=; [ $drv = v87 ] && E="VK_DRIVER_FILES=$V87"
		env -u VK_ICD_FILENAMES -u VK_DRIVER_FILES HOME=$h MESA_SHADER_CACHE_DISABLE=true $E \
			timeout -k 5 150 ./upchain_next "$c.spec" "$c" > "$c.$drv.log" 2>&1 &
		pid=$!
		while kill -0 $pid 2>/dev/null; do
			[ "$(cat $z/temp)" -ge 82000 ] && { kill $pid; hot=$((hot + 1)); echo "HOT $c $drv killed at $(cat $z/temp)" | tee -a "$OUT"; }
			sleep 0.2
		done
		wait $pid; rc=$?; rm -rf "$h"
		t="driver=$drv start_mc=$s end_mc=$(cat $z/temp) fan=$f0,$(fan) rc=$rc"
		grep -E '^(device|caps|CHAIN|PASS|SKIP)' "$c.$drv.log" | sed "s|\$| $t|" | tee -a "$OUT"
		[ $rc = 0 ] || { echo "FAILED $c $drv rc=$rc: $(grep -vE '^(device|caps|image)' "$c.$drv.log" | tail -3 | tr '\n' ' ')" | tee -a "$OUT"; }
		samples_of "$c.$drv.log" pi5 $drv | tee -a "$R/samples.txt"
		for f in pic-*.rgba; do [ -f "$f" ] && mv "$f" "$R/${f%.rgba}.$drv.rgba"; done
		n=$((n + 1))
	done
done
echo "BENCH_DONE runs=$n chains=$(grep -c '^CHAIN' "$OUT") hot=$hot" | tee -a "$OUT"
sleep 5

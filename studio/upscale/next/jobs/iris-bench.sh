#!/bin/bash
# The Iris 5100's upchain part, run by iris-upnext.sh inside a konsole on the KDE screen.
#   iris-bench.sh RUN_DIR DEADLINE_EPOCH
# Private HasVK, one process per chain, cooled to 60 C first (at most 60 s). Thermal guard: at 95 C
# the chain is stopped and the bench ends (STOPPED_HOT). Writes RUN_DIR/bench.txt and bench.done.
set -uo pipefail
D=$(cd "$(dirname "$0")" && pwd); R=$1; END=$2; cd "$D"; source "$D/common.sh"
m=${HASVK:-$HOME/.local/share/command-os/iris/mesa27-7fb148e3-native-v}
pkg=${THERMAL_ZONE:-$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done | head -1)}
OUT=$R/bench.txt; : > "$OUT"
trap 'echo "BENCH_END $(date +%T)" >> "$OUT"; touch "$R/bench.done"' EXIT
CHAINS=${CHAINS:-sep_bilinear_f sep_nis_f sep_nis_gather_f sep_bilinear_c sep_nis_px_c sep_nis_cs sep_nis_cs16 sep_nis_cs_half}
W=$R/work; mkdir -p "$W"; for f in bin/*.spv bin/*.rgba16f bin/nis_push.txt next.spec.in; do ln -sf "$D/$f" "$W/"; done
ln -sf "$D/in720.rgba" "$W/in720.rgba"; ln -sf "$D/bin/upchain_next" "$W/upchain_next"
cd "$W"
echo "upscale-next on the Iris 5100 (HasVK $(basename "$m")): $(echo $CHAINS | wc -w) chains, until $(date -d @$END +%T)"
n=0; stop=
# checkerboard prototype first (short): columns, both history filters, vs its own bilinear pass,
# on the system driver and the private HasVK
if [ -x "$D/bin/vk_resolve" ]; then
	for drv in system hasvk; do
		for i in $(seq 1 15); do [ "$(cat $pkg/temp)" -le 60000 ] && break; sleep 2; done
		s=$(cat $pkg/temp); h=$(mktemp -d)
		if [ $drv = hasvk ]; then set -- LD_LIBRARY_PATH="$m/lib64" VK_DRIVER_FILES="$m/hasvk.json" VK_ICD_FILENAMES="$m/hasvk.json"; else set --; fi
		echo "checkerboard prototype, $drv driver"
		env -u VK_ICD_FILENAMES -u VK_DRIVER_FILES HOME=$h XDG_CACHE_HOME=$h/cache CB_TIME_PATTERN=1 "$@" \
			timeout -k 5 ${CB_TIMEOUT:-150} "$D/bin/vk_resolve" "$D/bin/cb" ${CB_PASSES:-150} > "cb.$drv.log" 2>&1 &
		pid=$!; hot=
		while kill -0 $pid 2>/dev/null; do [ "$(cat $pkg/temp)" -ge 95000 ] && { kill $pid; hot=1; }; sleep 0.2; done
		wait $pid; rc=$?; rm -rf "$h"
		sed "s|^|CB |; s|\$| driver=$drv start_mc=$s end_mc=$(cat $pkg/temp) rc=$rc|" "cb.$drv.log" | tee -a "$OUT"
		[ -n "$hot" ] && { echo "STOPPED_HOT checkerboard $drv at 95 C" | tee -a "$OUT"; stop=1; break; }
		cb_samples "cb.$drv.log" iris5100 $drv | tee -a "$R/samples.txt"
	done
else echo "CB_NOT_BUILT $(tail -2 "$D/bin/vk_resolve.build.log" 2>/dev/null | tr '\n' ' ')" | tee -a "$OUT"; fi
[ -n "$stop" ] && CHAINS=
for c in $CHAINS; do
	[ "$(date +%s)" -lt $((END - 20)) ] || { echo "TIME_UP before $c" | tee -a "$OUT"; break; }
	for i in $(seq 1 30); do [ "$(cat $pkg/temp)" -le 60000 ] && break; sleep 2; done
	s=$(cat $pkg/temp); spec_for "$c" "$c.spec"; h=$(mktemp -d)
	env HOME=$h LD_LIBRARY_PATH="$m/lib64" VK_DRIVER_FILES="$m/hasvk.json" VK_ICD_FILENAMES="$m/hasvk.json" XDG_CACHE_HOME=$h/cache \
		timeout -k 5 150 ./upchain_next "$c.spec" "$c" > "$c.log" 2>&1 &
	pid=$!; hot=
	while kill -0 $pid 2>/dev/null; do
		[ "$(cat $pkg/temp)" -ge 95000 ] && { kill $pid; hot=1; }
		sleep 0.2
	done
	wait $pid; rc=$?; rm -rf "$h"
	t="driver=hasvk start_mc=$s end_mc=$(cat $pkg/temp) rc=$rc"
	grep -E '^(device|caps|CHAIN|PASS|SKIP)' "$c.log" | sed "s|\$| $t|" | tee -a "$OUT"
	[ $rc = 0 ] || echo "FAILED $c rc=$rc: $(grep -vE '^(device|caps|image)' "$c.log" | tail -3 | tr '\n' ' ')" | tee -a "$OUT"
	[ -n "$hot" ] && { echo "STOPPED_HOT $c at 95 C" | tee -a "$OUT"; break; }
	samples_of "$c.log" iris5100 hasvk | tee -a "$R/samples.txt"
	for f in pic-*.rgba; do [ -f "$f" ] && mv "$f" "$R/"; done
	n=$((n + 1))
done
echo "BENCH_DONE runs=$n chains=$(grep -c '^CHAIN' "$OUT")" | tee -a "$OUT"
sleep 5

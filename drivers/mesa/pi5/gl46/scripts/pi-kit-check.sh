#!/bin/bash
# Pi: all of this lane's own GPU checks for one private kit, in one hold of the shared GPU lock.
#   pi-kit-check.sh KIT OUT [LISTS...]      (from ~/claude-gl46; KIT holds the libraries)
# Order: tests/stageprobe, tests/probe16k (all cases), then each CTS case list (lists/NAME.txt)
# through pi-cts.sh. The caller wraps it:
#   flock ~/claude-gpu.lock env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD ./pi-kit-check.sh ...
# Each step has its own time limit and the whole run stops starting steps after 1100 s so one
# lock hold stays under the 20-minute rule. Writes OUT/summary.txt. Fan at full while it runs.
set -u
here=$(cd "$(dirname "$0")" && pwd)
kit=$(cd "$1" && pwd); out=$2; shift 2
mkdir -p "$out"; out=$(cd "$out" && pwd)
t0=$(date +%s); left(){ echo $(( 1100 - ($(date +%s) - t0) )); }
# Fan: the caller wraps this script: flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD <script> ...
# (owner rule: fan on auto, max only while testing; the script never sets the fan itself).
zone=/sys/class/thermal/thermal_zone0
# Kit layout: the EGL vendor file and library links pi-cts.sh and the probes expect.
(cd "$kit"; ln -sf libEGL_mesa.so.0.0.0 libEGL_mesa.so.0; ln -sf libgbm.so.1.0.0 libgbm.so.1
 printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/libEGL_mesa.so.0"}}\n' "$kit" > egl.json
 printf '{"file_format_version":"1.0.1","ICD":{"api_version":"1.4.370","library_arch":"64","library_path":"%s/libvulkan_broadcom.so"}}\n' "$kit" > icd.json)
home=$(mktemp -d /tmp/claude-gl46-home.XXXXXX)
run(){ env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD HOME="$home" EGL_PLATFORM=surfaceless \
  __EGL_VENDOR_LIBRARY_FILENAMES="$kit/egl.json" LD_LIBRARY_PATH="$kit" MESA_SHADER_CACHE_DISABLE=true "$@"; }
: > "$out/summary.txt"
echo "KIT $kit $(date -u +%FT%TZ) temp $(( $(cat $zone/temp) / 1000 ))C" >> "$out/summary.txt"
(cd "$kit"; run timeout 300 ./stageprobe > "$out/stageprobe.out" 2> "$out/stageprobe.err"; echo "rc=$?" >> "$out/stageprobe.out")
echo "stageprobe: $(grep '^END' "$out/stageprobe.out")" >> "$out/summary.txt"
grep ' FAIL' "$out/stageprobe.out" | sed 's/^/  /' >> "$out/summary.txt"
grep 'tessellated draw was dropped' "$out/stageprobe.err" | sort -u | sed 's/^/  /' >> "$out/summary.txt"
(cd "$kit"; run timeout 120 ./shaderops > "$out/shaderops.out" 2>&1; echo "rc=$?" >> "$out/shaderops.out")
echo "shaderops: $(grep '^END' "$out/shaderops.out")" >> "$out/summary.txt"
grep ' FAIL\|^  \|^SKIP' "$out/shaderops.out" | sed 's/^/  /' >> "$out/summary.txt"
(cd "$kit"; run timeout 300 ./probe16k > "$out/probe16k.out" 2> "$out/probe16k.err"; echo "rc=$?" >> "$out/probe16k.out")
echo "probe16k: $(grep '^END' "$out/probe16k.out")" >> "$out/summary.txt"
grep ' FAIL' "$out/probe16k.out" | sed 's/^/  /' >> "$out/summary.txt"
for l in "$@"; do
  t=$(left); [ "$t" -gt 60 ] || { echo "cts $l: not started (time)" >> "$out/summary.txt"; continue; }
  LIMIT=$t "$here/pi-cts.sh" gl "$kit" "$here/lists/$l.txt" "$out/cts-$l" > "$out/cts-$l.log" 2>&1
  r=$(cat "$out/cts-$l"/part-*.qpa 2>/dev/null | awk '/^#beginTestCaseResult/{c=$2} /StatusCode=/{match($0,/StatusCode="[A-Za-z]*"/); print substr($0,RSTART+12,RLENGTH-13), c}')
  echo "cts $l: $(echo "$r" | awk '{print $1}' | sort | uniq -c | tr '\n' ' ')" >> "$out/summary.txt"
  echo "$r" | awk '$1!="Pass" && $1!="NotSupported"' | sed 's/^/  /' >> "$out/summary.txt"
done
rm -rf "$home"
echo "END $(( $(date +%s) - t0 )) s" >> "$out/summary.txt"
cat "$out/summary.txt"

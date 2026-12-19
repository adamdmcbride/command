#!/bin/bash
# Pi: imgw on one Vulkan driver (an ICD json or a prefix dir), every case in its own process.
#   pi-imgw.sh PREFIX|ICD.json OUT [filters...]
# Run as: flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 pi-imgw.sh ...
set -u
here=$(dirname "$(readlink -f "$0")"); d=$1; out=$2; shift 2; mkdir -p "$out"
if [ -d "$d" ]; then icd=$out/icd.json; lib=$(cd "$d" && pwd); [ -e "$lib/libvulkan_broadcom.so" ] || lib=$lib/lib
  echo "{\"file_format_version\":\"1.0.1\",\"ICD\":{\"api_version\":\"1.3.370\",\"library_arch\":\"64\",\"library_path\":\"$lib/libvulkan_broadcom.so\"}}" > "$icd"
else icd=$d; fi
mkdir -p "$out/home"
echo "start $(date -u +%T) temp=$(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C icd=$icd" | tee "$out/imgw.txt"
filters=${*:-img- lin- ssbo- frag-}
for f in $filters; do
  env HOME=$out/home VK_DRIVER_FILES=$icd MESA_SHADER_CACHE_DISABLE=true timeout 120 "$here/${IMGW_BIN:-imgw}" "$f" 2>&1 | grep -E "IMGW|device=|FAIL" | tee -a "$out/imgw.txt"
done
echo "end $(date -u +%T) temp=$(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C" | tee -a "$out/imgw.txt"

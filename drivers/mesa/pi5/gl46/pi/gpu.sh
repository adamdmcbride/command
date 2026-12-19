#!/bin/sh
# Pi side (Command OS r26, user steamos): run one short GPU command against a
# private kit, under the shared rules. Usage:  gpu.sh KITDIR LIMIT_SECONDS cmd...
# - refuses if another deqp/glcts run is active or the kernel is not Command OS r26
# - private libraries only (EGL vendor json, Vulkan ICD json, LD_LIBRARY_PATH)
# - throwaway HOME and caches under ~/claude-gl46/home.$$
# - no fan writes: run it under `flock ~/claude-gpu.lock command-fan-max -- ...`
set -u
kit=$(cd "$1" && pwd); limit=$2; shift 2
case "$(uname -r)" in *command-pi5-r26*) ;; *) echo "REFUSE kernel $(uname -r)"; exit 3;; esac
if pgrep -a deqp >/dev/null || pgrep -a glcts >/dev/null; then echo "REFUSE busy: $(pgrep -a deqp; pgrep -a glcts)"; exit 3; fi
test "$limit" -le 900 || { echo "REFUSE limit over 15 minutes"; exit 3; }
printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/libEGL_mesa.so.0"}}\n' "$kit" > "$kit/egl.json"
printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/libvulkan_broadcom.so","api_version":"1.4.0"}}\n' "$kit" > "$kit/icd.json"
h=$HOME/claude-gl46/home.$$; mkdir -p "$h"
restore() { rm -rf "$h"; }
trap restore EXIT INT TERM
echo "START $(date -u +%FT%TZ) temp=$(cat /sys/class/thermal/thermal_zone0/temp) kit=$kit"
env HOME="$h" XDG_CACHE_HOME="$h/cache" MESA_SHADER_CACHE_DISABLE=1 \
    __EGL_VENDOR_LIBRARY_FILENAMES="$kit/egl.json" VK_DRIVER_FILES="$kit/icd.json" \
    LD_LIBRARY_PATH="$kit${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    timeout -k 10 "$limit" "$@"
rc=$?
echo "STOP $(date -u +%FT%TZ) rc=$rc temp=$(cat /sys/class/thermal/thermal_zone0/temp)"
exit $rc

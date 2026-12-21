#!/bin/bash
# Queue the Pi 5 upscale-next job (deploy.sh pi --start runs this with nohup). Builds upchain_next
# first (no lock needed), refuses if two upscale-next jobs are already queued or running, then
# waits for the GPU lock like every Pi job:
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 ~/claude-upnext/pi-upnext.sh
set -uo pipefail
D=$(cd "$(dirname "$0")" && pwd); cd "$D"
source "$D/common.sh"
q=$(pgrep -fc "claude-gpu.lock command-fan-max .*claude-upnext/pi-upnext.sh" || true)
[ "${q:-0}" -lt 2 ] || { echo "UPNEXT_PI_START refused: $q upscale-next jobs already queued (at most 2)"; exit 49; }
IN=8a12766b34c8e6ee898ab8847db51823ebb7ab439c45420ea61786ef0d91f46e   # R-0670's scene input
[ -f in720.rgba ] || cp "$HOME/claude-upt/in720.rgba" in720.rgba
[ "$(sha256sum in720.rgba | cut -d' ' -f1)" = $IN ] || { echo "UPNEXT_PI_START bad in720.rgba"; exit 48; }
lib=-lvulkan; ls /usr/lib*/libvulkan.so /usr/lib/*/libvulkan.so >/dev/null 2>&1 || lib=$(ls /usr/lib*/libvulkan.so.1 /usr/lib/*/libvulkan.so.1 2>/dev/null | head -1)
[[ bin/upchain_next -nt upchain_next.cpp && bin/upchain_next -nt upchain.h ]] || g++ -O2 -std=c++17 upchain_next.cpp $lib -o bin/upchain_next || { echo "UPNEXT_PI_START upchain_next did not build"; exit 1; }
cb_build || echo "UPNEXT_PI_START checkerboard vk_resolve did not build (see bin/vk_resolve.build.log); the job goes on without it"
echo "UPNEXT_PI_START queued $(date +%T); results in $D/runs/"
exec flock "$HOME/claude-gpu.lock" command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 "$D/pi-upnext.sh"

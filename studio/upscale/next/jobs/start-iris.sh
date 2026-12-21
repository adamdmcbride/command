#!/bin/bash
# Start the Iris 5100 upscale-next job (deploy.sh iris --start runs this over SSH). Builds
# upchain_next first (no lock needed), then hands iris-upnext.sh to systemd --user so it outlives
# the SSH session (logind KillUserProcesses) and waits for the Iris run lock there:
#   XDG_RUNTIME_DIR=/run/user/1000 systemd-run --user --collect --unit=claude-upnext-iris ~/claude-upnext/iris-upnext.sh
set -uo pipefail
D=$(cd "$(dirname "$0")" && pwd); cd "$D"
source "$D/common.sh"
export XDG_RUNTIME_DIR=/run/user/$(id -u)
systemctl --user is-active -q claude-upnext-iris && { echo "UPNEXT_IRIS_START refused: claude-upnext-iris is already queued or running"; exit 49; }
IN=8a12766b34c8e6ee898ab8847db51823ebb7ab439c45420ea61786ef0d91f46e   # R-0670's scene input
[ "$(sha256sum in720.rgba 2>/dev/null | cut -d' ' -f1)" = $IN ] || { echo "UPNEXT_IRIS_START bad or missing in720.rgba"; exit 48; }
lib=-lvulkan; ls /usr/lib*/libvulkan.so /usr/lib/*/libvulkan.so >/dev/null 2>&1 || lib=$(ls /usr/lib*/libvulkan.so.1 /usr/lib/*/libvulkan.so.1 2>/dev/null | head -1)
[[ bin/upchain_next -nt upchain_next.cpp && bin/upchain_next -nt upchain.h ]] || ${CXX:-c++} -O2 -std=c++17 upchain_next.cpp $lib -o bin/upchain_next \
	|| { echo "UPNEXT_IRIS_START upchain_next did not build (needs a C++17 compiler and vulkan/vulkan.h)"; exit 1; }
cb_build || echo "UPNEXT_IRIS_START checkerboard vk_resolve did not build (see bin/vk_resolve.build.log); the job goes on without it"
systemd-run --user --collect --unit=claude-upnext-iris "$D/iris-upnext.sh" && echo "UPNEXT_IRIS_START queued $(date +%T); results in $D/runs/, journalctl --user -u claude-upnext-iris"

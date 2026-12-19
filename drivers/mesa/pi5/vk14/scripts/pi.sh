#!/bin/bash
# M3: copy an M5 build kit to the Pi (~/claude-vk14/RUN) and run this lane's GPU checks there.
#   pi.sh RUN [test ...]        default tests: drawparams fp64 misc
#   GODOT_FPLUS=1: also check that Godot starts Forward+ on the kit (scripts/godot-fplus.sh)
#   PI_STAGE_ONLY=1: copy the kit, tools, spv and pi-run.sh to the Pi and stop (no GPU use)
# Private driver only (the test programs dlopen the kit's libvulkan_broadcom.so directly; the
# kit's icd.json is for VK_DRIVER_FILES with the loader). Throwaway HOME, fan held at max by
# command-fan-max while testing (automatic after), GPU shared through flock ~/claude-gpu.lock.
# Lock rule: never wait or poll inside the lock. Waiting for other CTS runs happens before
# flock; inside it only the GPU checks run, under a hard 19-minute timeout. Exits 9 if the
# Pi is not on Command OS r26 or later.
set -euo pipefail
RUN=$1; shift || true
TESTS=${*:-drawparams fp64 misc}
here=$(cd "$(dirname "$0")/.." && pwd)
M5K=Developer/command-build/command-os/work/claude-vk14/$RUN/kit
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
scp -qr "m5:$M5K" "$tmp/kit"
(cd "$tmp/kit" && sha256sum -c --quiet SHA256SUMS 2>/dev/null || shasum -a 256 -c --quiet SHA256SUMS)
k=claude-vk14/$RUN
cat > "$tmp/kit/icd.json" <<EOF
{ "file_format_version": "1.0.1",
  "ICD": { "library_path": "/home/steamos/$k/libvulkan_broadcom.so", "api_version": "1.4.370" } }
EOF
# The checks run from a file: command-fan-max does not pass stdin on, so a
# "bash -s" heredoc ran nothing once the wrapper was added.
cat > "$tmp/kit/pi-run.sh" <<EOF
set -u
cd ~/$k
# inside the lock: no waiting; a CTS run started outside the lock means try later
pgrep -x deqp-vk >/dev/null || pgrep -x glcts >/dev/null && { echo PI_BUSY; exit 8; }
h=\$(mktemp -d); trap 'rm -rf "\$h"' EXIT
echo "PI \$(uname -r) temp \$(cat /sys/class/thermal/thermal_zone0/temp)"
for t in $TESTS; do
  timeout 300 env HOME="\$h" VKT_GPU=1 MESA_SHADER_CACHE_DISABLE=true ./\$t ./libvulkan_broadcom.so ./spv > "\$t.gpu.out" 2>&1
  echo "PITEST \$t rc=\$? \$(grep -c '^FAIL' \$t.gpu.out) fails: \$(tail -n 1 \$t.gpu.out)"
  grep '^FAIL' "\$t.gpu.out" | head -n 8
done
[ "${GODOT_FPLUS:-0}" = 1 ] && bash ~/$k/godot-fplus.sh $RUN
echo "PI temp \$(cat /sys/class/thermal/thermal_zone0/temp)"
EOF
cp "$here/scripts/godot-fplus.sh" "$tmp/kit/"
ssh pi5-command "uname -r | grep -Eq 'command-pi5-r(2[6-9]|[3-9][0-9])' || { echo 'NOT_COMMAND_OS'; exit 9; }; mkdir -p ~/$k"
scp -qr "$tmp/kit/." "pi5-command:$k/"
[ "${PI_STAGE_ONLY:-0}" = 1 ] && { echo "PI_STAGED ~/$k tests: $TESTS"; exit 0; }
# wait for other CTS runs outside the lock (up to 90 min), then hold it at most 19 min
ssh pi5-command "for i in \$(seq 180); do pgrep -x deqp-vk >/dev/null || pgrep -x glcts >/dev/null || break; sleep 30; done"
ssh pi5-command "flock ~/claude-gpu.lock command-fan-max -- timeout -k 10 1140 env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD bash ~/$k/pi-run.sh"

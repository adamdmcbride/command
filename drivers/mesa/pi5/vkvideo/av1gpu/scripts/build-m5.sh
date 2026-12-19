#!/bin/bash
# From this Mac: syncs av1gpu to the M5 work dir and builds it in the Lima
# aarch64 guest (-j4, only with >= 3 GB guest memory free).
#   scripts/build-m5.sh [UPSTREAM_CLONE] [VULKAN_HEADERS_TARBALL]
# The upstream clone is copied so the guest needs no network; fetch.sh still
# checks the pinned commit and licence hashes before patching.
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
clone=${1:-}
vkh=${2:-}
W=Developer/command-build/command-os/work/claude-vkvideo/av1gpu
ssh m5 "mkdir -p ~/$W/src ~/$W/dl"
rsync -a --delete --exclude build "$here/" "m5:$W/src/av1gpu/"
[ -n "$clone" ] && rsync -a "$clone/" "m5:$W/dl/av1-xbox-one/"
[ -n "$vkh" ] && rsync -a "$vkh" "m5:$W/dl/"
ssh m5 "cd ~/Developer/command-build/command-os && builder/guest bash -c '
set -e
a=\$(free -g | awk \"/^Mem:/{print \\\$7}\")
[ \"\${a:-0}\" -ge 3 ] || { echo \"guest memory available \${a}G < 3G, not building\"; exit 3; }
G=/mnt/command-os/work/claude-vkvideo/av1gpu
cd \$G
mkdir -p up
[ -d up/av1-xbox-one/.git ] || cp -a dl/av1-xbox-one up/av1-xbox-one
bash src/av1gpu/fetch.sh \$G/up
if [ ! -d vkh/Vulkan-Headers-1.4.363 ]; then
  mkdir -p vkh && echo \"cbaf687d3c59b9666fe080e7f8396b6b4f4d344a768ee6b337c59852f4526b68  dl/Vulkan-Headers-1.4.363.tar.gz\" | sha256sum -c --quiet
  tar xzf dl/Vulkan-Headers-1.4.363.tar.gz -C vkh
fi
cmake -S src/av1gpu -B build -G Ninja -DAV1GPU_UPSTREAM=\$G/up/libav1 -DVULKAN_HEADERS=\$G/vkh/Vulkan-Headers-1.4.363/include \${CMAKE_ARGS:-} > build.log 2>&1 || { tail -30 build.log; exit 1; }
timeout -k 10 1200 ninja -C build -j4 -k 0 >> build.log 2>&1 || { grep -E \"error|Error\" -A3 build.log | head -150; exit 1; }
./build/av1gpu_layout_check
ls -l build/av1gpu
'"
echo "VERDICT build ok"

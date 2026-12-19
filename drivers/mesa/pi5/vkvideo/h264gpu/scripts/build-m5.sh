#!/bin/bash
# From this Mac: syncs h264gpu to the M5 work dir and builds it in the Lima
# aarch64 guest: shaders (glslang/spirv-val from Debian, unpacked by
# fetch-tools.sh) and the decoder (-j4, only with >= 4 GB guest memory free).
# Needs scripts/fetch-tools.sh and scripts/build-deps.sh to have run once.
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
W=Developer/command-build/command-os/work/claude-vkvideo/h264gpu
ssh m5 "mkdir -p ~/$W/src"
rsync -a --delete --exclude build "$here/" "m5:$W/src/h264gpu/"
ssh m5 "cd ~/Developer/command-build/command-os && builder/guest bash -c '
set -e
a=\$(free -g | awk \"/^Mem:/{print \\\$7}\")
[ \"\${a:-0}\" -ge 4 ] || { echo \"guest memory available \${a}G < 4G, not building\"; exit 3; }
G=/mnt/command-os/work/claude-vkvideo/h264gpu
cd \$G
if [ ! -d vkh/Vulkan-Headers-1.4.363 ]; then
  mkdir -p vkh && echo \"cbaf687d3c59b9666fe080e7f8396b6b4f4d344a768ee6b337c59852f4526b68  dl/Vulkan-Headers-1.4.363.tar.gz\" | sha256sum -c --quiet
  tar xzf dl/Vulkan-Headers-1.4.363.tar.gz -C vkh
fi
LD_LIBRARY_PATH=\$G/tools/root/usr/lib/aarch64-linux-gnu bash src/h264gpu/scripts/build-shaders.sh \$G/spv \$G/tools/root/usr/bin
cmake -S src/h264gpu -B build -G Ninja -DFFMPEG_PREFIX=\$G/ff/inst -DFFMPEG_SRC=\$G/ff/patched -DVULKAN_HEADERS=\$G/vkh/Vulkan-Headers-1.4.363/include > build.log 2>&1 || { tail -30 build.log; exit 1; }
timeout -k 10 600 ninja -C build -j4 >> build.log 2>&1 || { grep -E \"error|warning\" -A3 build.log | head -80; exit 1; }
grep -c warning build.log || true
ls -l build/h264gpu
'"
echo "VERDICT build ok"

#!/bin/bash
# From this Mac: copies vp9gpu (sources, SPIR-V from the M5, the pinned libvpx
# clone, clips with reference MD5s, official vectors) to the Pi and builds it
# there on the CPU at nice 19. Does not open the GPU.
#   scripts/pi-stage.sh
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
W=Developer/command-build/command-os/work/claude-vkvideo/vp9gpu
P=pi5-command
D=claude-vkvideo/vp9gpu
st=$(mktemp -d)
trap 'rm -rf "$st"' EXIT
ssh $P "mkdir -p ~/$D/src ~/$D/dl ~/$D/spv ~/$D/clips ~/$D/vectors"
rsync -a --delete --exclude build "$here/" "$P:$D/src/vp9gpu/"
# M5 -> Mac staging -> Pi (the M5 and the Pi do not talk to each other directly)
rsync -a "m5:$W/spv/" "$st/spv/"
rsync -a "m5:$W/dl/libvpx" "$st/dl/"
rsync -a --include='*.ivf' --include='*.ivf.md5' --exclude='*' "m5:$W/clips/" "$st/clips/"
rsync -a "m5:$W/vectors/" "$st/vectors/"
rsync -a --delete "$st/spv/" "$P:$D/spv/"
rsync -a "$st/dl/libvpx" "$P:$D/dl/"
rsync -a "$st/clips/" "$P:$D/clips/"
rsync -a "$st/vectors/" "$P:$D/vectors/"
ssh $P "bash ~/$D/src/vp9gpu/scripts/pi-build.sh"
echo "VERDICT staged on the Pi (not run on the GPU)"

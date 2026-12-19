#!/bin/bash
# From this Mac: copies h264gpu sources, the test clips with their references
# and the lavapipe-passing ITU streams to the Pi (ssh pi5-command, user
# steamos) and builds there on the CPU only, at nice 19: the patched FFmpeg
# (h264 decoder only), the shaders and the decoder. Opens no GPU and installs
# nothing. Needs the FFmpeg tarball from the M5 (fetched with its sha256).
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
P=claude-vkvideo/h264gpu
M=Developer/command-build/command-os/work/claude-vkvideo/h264gpu
st=$(mktemp -d "${TMPDIR:-/tmp}/h264gpu-stage.XXXXXX")
trap 'rm -rf "$st"' EXIT
ssh pi5-command "mkdir -p ~/$P/{src,dl,clips,ref,conf,home,runs}"
rsync -a --delete --exclude build "$here/" "pi5-command:$P/src/"
# FFmpeg tarball and Vulkan headers come from the M5 copies (checked below).
rsync -a "m5:$M/dl/ffmpeg-7.1.6.tar.xz" "m5:$M/dl/Vulkan-Headers-1.4.363.tar.gz" "$st/"
rsync -a "$st/" "pi5-command:$P/dl/"
rsync -a "m5:$M/t/clips/" "$st/clips/" && rsync -a "$st/clips/" "pi5-command:$P/clips/"
rsync -a "m5:$M/t/ref/" "$st/ref/" && rsync -a "$st/ref/" "pi5-command:$P/ref/"
if ssh m5 "test -s ~/$M/t/conf/pass.txt"; then
  mkdir -p "$st/conf"
  rsync -a "m5:$M/t/conf/pass.txt" "$st/conf/"
  for n in $(ssh m5 "cat ~/$M/t/conf/pass.txt"); do
    rsync -aL "m5:$M/t/conf/$n.bs" "m5:$M/t/conf/$n.md5" "$st/conf/"
  done
  rsync -a "$st/conf/" "pi5-command:$P/conf/"
fi
ssh pi5-command "bash ~/$P/src/scripts/pi-build.sh"

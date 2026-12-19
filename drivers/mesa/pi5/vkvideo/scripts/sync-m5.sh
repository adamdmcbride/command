#!/bin/bash
# Mac side: copies this lane's inputs to the M5 work dir (work/claude-vkvideo).
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
dst=m5:Developer/command-build/command-os/work/claude-vkvideo
ssh m5 'mkdir -p ~/Developer/command-build/command-os/work/claude-vkvideo/patches ~/Developer/command-build/command-os/work/claude-vkvideo/tools'
rsync -a "$here/scripts/vkvideo.sh" "$here/scripts/tests.sh" "$here/scripts/run-m5.sh" "$here/../combined/scripts/segv.c" \
  "$here/../combined/next/Pi5-next.patch" "$here/series" "$dst/"
rsync -a "$here/patches/" "$dst/patches/"
rsync -a "$here/tools/" "$dst/tools/"
# The vk14 lane's series for STACK=1 builds, read from its branch (VK14 = commit), into our
# own work dir; nothing of the vk14 lane's own folders is used.
VK14=${VK14:-e05f1ce}
t=$(mktemp -d); mkdir -p "$t/patches"
# VK14_UPTO=NNNN keeps the series up to and including that patch number.
git -C "$here" show "$VK14:components/mesa/pi5/vk14/series" |
  awk -v u="${VK14_UPTO:-}" '{print} u != "" && index($0, u "-") == 1 {exit}' > "$t/series"
for n in $(grep -v '^#' "$t/series" | grep .); do git -C "$here" show "$VK14:components/mesa/pi5/vk14/patches/$n" > "$t/patches/$n"; done
echo "$VK14 ${VK14_UPTO:-all}" > "$t/commit"
rsync -a --delete "$t/" "$dst/vk14/"; rm -rf "$t"
rsync -a "$here/series-vk14" "$here/series-vk14-0042" "$dst/"

#!/bin/bash
# M5 host wrapper for the Pi 5 Vulkan Video lane (adapted from the vk14 lane's run-m5.sh):
# takes the gl27-claude-vkvideo build slot, waits for 5 GiB of guest memory, runs
# vkvideo.sh in the guest, releases the slot.
#   run-m5.sh RUN [STACK=1] [EXPORT=1] [TESTS=0]
set -u
B=$HOME/Developer/command-build
RUN=${1:-v1}
LANE=gl27-claude-vkvideo
cd "$B/command-os"
"$B/build-lock.sh" take $LANE
trap '"$B/build-lock.sh" release $LANE' EXIT
while :; do
 a=$(builder/guest sh -c "free -g | awk '/^Mem:/{print \$7}'")
 [ "${a:-0}" -ge 5 ] && break
 echo "guest memory available ${a}G, waiting"; sleep 60
done
builder/guest timeout -k 10 3000 env RUN="$RUN" EXPORT="${EXPORT:-0}" TESTS="${TESTS:-1}" STACK="${STACK:-0}" SERIES="${SERIES:-series}" TOOLS="${TOOLS:-}" SHIMTESTS="${SHIMTESTS:-}" GEN="${GEN:-0}" bash /mnt/command-os/work/claude-vkvideo/vkvideo.sh
echo "VERDICT rc=$?"

#!/bin/bash
# M5 host wrapper for the Vulkan 1.4 lane: waits for guest memory and a build slot,
# runs vk14.sh in the guest, releases the slot.  RUN=name [EXPORT=1] [TESTS=0] [TOOLS=..] [SHIMTESTS=..]
set -u
B=$HOME/Developer/command-build
RUN=${1:-v1}
LANE=gl27-claude-vk14
cd "$B/command-os"
"$B/build-lock.sh" take $LANE
trap '"$B/build-lock.sh" release $LANE' EXIT
# The guest has 12 GiB in all, so wait until at least 5 GiB is available (guest has 11 GiB; build-lock.sh serialises gl27- lanes).
while :; do
 a=$(builder/guest sh -c "free -g | awk '/^Mem:/{print \$7}'")
 [ "${a:-0}" -ge 5 ] && break
 echo "guest memory available ${a}G, waiting"; sleep 60
done
builder/guest timeout 3000 env RUN="$RUN" EXPORT="${EXPORT:-0}" TESTS="${TESTS:-1}" TOOLS="${TOOLS:-}" SHIMTESTS="${SHIMTESTS:-}" bash /mnt/command-os/work/claude-vk14/vk14.sh
echo "VERDICT rc=$?"

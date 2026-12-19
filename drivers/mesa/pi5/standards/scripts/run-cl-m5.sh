#!/bin/bash
# M5 host: takes the standards build slot and builds rusticl with build-cl.sh (S=tree, B=build dir).
set -u
B=$HOME/Developer/command-build
until [ "$(cd $B/command-os && builder/guest awk "/MemAvailable/{print int(\$2/1048576)}" /proc/meminfo)" -ge "${MINFREE:-5}" ]; do sleep 60; done
"$B/build-lock.sh" take gl27-claude-standards
trap "\"$B/build-lock.sh\" release gl27-claude-standards" EXIT
cd "$B/command-os"
builder/guest timeout 5400 env S="$S" B="$BDIR" JOBS=${JOBS:-8} bash /mnt/command-os/work/claude-standards/build-cl.sh
echo "VERDICT rc=$?"

#!/bin/bash
# M5 host: takes the standards build slot, builds Pi5-next + a standards stack with combine.sh, runs T1-T5.
#   run-combine-m5.sh RUN EXTRAPATCH     (EXTRAPATCH relative to work/claude-standards)
set -u
B=$HOME/Developer/command-build; RUN=$1; EXTRA=${2:-}
until [ "$(cd $B/command-os && builder/guest awk '/MemAvailable/{print int($2/1048576)}' /proc/meminfo)" -ge "${MINFREE:-6}" ]; do sleep 60; done
"$B/build-lock.sh" take gl27-claude-standards
trap '"$B/build-lock.sh" release gl27-claude-standards' EXIT
cd "$B/command-os"
builder/guest timeout 3600 env RUN="$RUN" FROMPATCH=1 KIT=1 PATCHFILE=Pi5-next.patch EXTRAPATCH="$EXTRA" bash /mnt/command-os/work/claude-standards/combine.sh
echo "VERDICT rc=$?"

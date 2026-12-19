#!/bin/bash
# M5 host wrapper for the perf lane: take the gl27-claude-perf build slot (only one gl27-* lane builds
# at a time), wait for >= 5 GB available guest memory, run build.sh in the guest, release the slot.
#   run-m5.sh RUN [VAR=value ...]
set -u
B=$HOME/Developer/command-build
RUN=${1:?run name}; shift
"$B/build-lock.sh" take gl27-claude-perf
trap '"$B/build-lock.sh" release gl27-claude-perf' EXIT
cd "$B/command-os"
until avail=$(builder/guest sh -c "free -g | awk '/^Mem:/{print \$7}'") && [ "${avail:-0}" -ge 5 ]; do
  echo "waiting: available ${avail:-?} GB"; sleep 60; done
builder/guest timeout 3600 env RUN="$RUN" "$@" bash /mnt/command-os/work/claude-perf/build.sh
echo "VERDICT rc=$?"

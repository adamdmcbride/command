#!/bin/bash
# M5 host wrapper for the GL 4.6 lane: take the gl27-claude-gl46 build slot, check guest memory,
# run build.sh in the guest, release the slot.   run-m5.sh RUN [VAR=value ...]
set -u
B=$HOME/Developer/command-build
RUN=${1:?run name}; shift
"$B/build-lock.sh" take gl27-claude-gl46
trap '"$B/build-lock.sh" release gl27-claude-gl46' EXIT
cd "$B/command-os"
# Coordinator rule (2026-12-18): go ahead when the guest's "available" memory is at least
# 5 GB; build-lock.sh already lets only one gl27-* lane build at a time.
until avail=$(builder/guest sh -c "free -g | awk '/^Mem:/{print \$7}'") && [ "${avail:-0}" -ge 5 ]; do
  echo "waiting: available ${avail:-?} GB"; sleep 60; done
builder/guest timeout 3600 env RUN="$RUN" "$@" bash /mnt/command-os/work/claude-gl46/build.sh
echo "VERDICT rc=$?"

#!/bin/bash
# M5 host wrapper: takes a build slot, runs combine.sh in the guest, releases the slot.
set -u
B=$HOME/Developer/command-build
RUN=${1:-c1}
"$B/build-lock.sh" take gl27-claude
trap '"$B/build-lock.sh" release gl27-claude' EXIT
cd "$B/command-os"
builder/guest timeout 3000 env RUN="$RUN" SPEED="${SPEED:-0}" FROMPATCH="${FROMPATCH:-0}" KIT="${KIT:-0}" PREFIX="${PREFIX:-0}" MERGE="${MERGE:-0}" PATCHFILE="${PATCHFILE:-Combined.patch}" EXTRAPATCH="${EXTRAPATCH:-}" GPUTEST="${GPUTEST:-}" TRACE3C="${TRACE3C:-}" bash /mnt/command-os/work/claude-combine18/combine.sh
echo "VERDICT rc=$?"

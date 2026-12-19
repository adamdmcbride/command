#!/bin/bash
# M5 host: take the perf build slot, run dev.sh in the guest.   dev-m5.sh RUN REF [INIT=1]
set -u
B=$HOME/Developer/command-build; RUN=${1:?}; REF=${2:?}; shift 2
"$B/build-lock.sh" take gl27-claude-perf; trap '"$B/build-lock.sh" release gl27-claude-perf' EXIT
cd "$B/command-os"
until avail=$(builder/guest sh -c "free -g | awk '/^Mem:/{print \$7}'") && [ "${avail:-0}" -ge 4 ]; do echo "waiting: available ${avail:-?} GB"; sleep 60; done
builder/guest timeout 3600 env RUN="$RUN" REF="$REF" "$@" bash /mnt/command-os/work/claude-perf/dev.sh
g=$?; W=$B/command-os/work/claude-perf/$RUN
grep -v 'Cannot open' "$W/chain" | grep -E '^(REF|steps|[0-9a-f]{64}|DONE)' ; echo "VERDICT rc=$(cat "$W/rc" 2>/dev/null || echo none) guest=$g"

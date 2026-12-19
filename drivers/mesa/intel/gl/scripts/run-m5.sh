#!/bin/bash
# M5 host wrapper (Intel GL lane): take build slot gl27-claude-intel-gl, wait for >= 5 GB available
# guest memory, run a guest script from work/claude-intel-gl/lane/scripts, release the slot.
#   run-m5.sh SCRIPT [VAR=value ...]
set -u
B=$HOME/Developer/command-build
S=${1:?guest script}; shift
"$B/build-lock.sh" take gl27-claude-intel-gl
trap '"$B/build-lock.sh" release gl27-claude-intel-gl' EXIT
cd "$B/command-os"
until avail=$(builder/guest sh -c "free -g | awk '/^Mem:/{print \$7}'") && [ "${avail:-0}" -ge 5 ]; do
  echo "waiting: available ${avail:-?} GB"; sleep 60; done
builder/guest timeout 5400 env "$@" bash /mnt/command-os/work/claude-intel-gl/lane/scripts/$S
echo "VERDICT $S rc=$?"

#!/bin/bash
# M5 host wrapper (this agent's lane): checks guest memory, takes the gl27-claude-standards build
# slot, runs a guest script from work/claude-standards, releases the slot.
#   run-m5.sh <script.sh> [VAR=value ...]
set -u
B=$HOME/Developer/command-build; R=$B/command-os/work/claude-standards
script=$1; shift
cd "$B/command-os"
while :; do a=$(builder/guest free -g | awk '/^Mem:/{print $7}'); [ "${a:-0}" -ge "${MINFREE:-6}" ] && break; echo "guest available ${a}G, waiting"; sleep 60; done
"$B/build-lock.sh" take gl27-claude-standards
trap '"$B/build-lock.sh" release gl27-claude-standards' EXIT
builder/guest timeout "${TIMEOUT:-5400}" env "$@" bash "/mnt/command-os/work/claude-standards/$script"
echo "VERDICT rc=$?"

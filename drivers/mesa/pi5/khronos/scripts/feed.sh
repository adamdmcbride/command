#!/bin/bash
# Pi: submit this lane's GPU work one command at a time (each waits for its job), so at most one job of mine is
# queued on ~/claude-gpu.lock besides the one running. Usage: feed.sh <file with one shell command per line>
K=$HOME/claude-khronos; cd $K
while IFS= read -r c; do [ -z "$c" ] || [ "${c:0:1}" = "#" ] && continue
  echo "$(date +%T) START $c"; bash -c "$c"; echo "$(date +%T) END rc=$? $c"; done < "$1"

#!/bin/bash
# Pi: this lane's GPU queue daemon (one instance, started by gpu.sh). Takes ~/claude-gpu.lock once per batch
# and, inside it, runs queued jobs in order until the next job would pass 19 minutes; then releases the lock
# and queues again. Exits after 10 idle minutes.
K=$HOME/claude-khronos; Q=$K/queue
exec 9> $Q/daemon.lock; flock -n 9 || exit 0
idle=0
while [ $idle -lt 200 ]; do
  if ! ls $Q/todo/*.job > /dev/null 2>&1; then idle=$((idle + 1)); sleep 3; continue; fi
  idle=0
  flock $HOME/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD bash $K/env/kq-inner.sh
done

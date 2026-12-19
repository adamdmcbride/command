#!/bin/bash
# Pi: run one GPU command through this lane's single GPU queue (scripts/kq.sh), so the lane never has
# more than one process waiting on ~/claude-gpu.lock. Usage like before: [KIT=next|lane] [GPU_TIMEOUT=s] gpu.sh <cmd...>
# The command runs inside the lock with the environment and working directory it was queued from, on the
# driver KIT selects (drv.sh); its stdout/stderr come back here; the exit code is the command's.
K=$HOME/claude-khronos; Q=$K/queue; mkdir -p $Q/todo $Q/out
id=$(date +%s%N)-$$; tmp=$Q/out/$id.new
{ export -p | grep -vE '^declare -x (BASH_|SHLVL|PWD|OLDPWD|_)='; printf 'cd %q\nT=%q\nCMD=(' "$PWD" "${GPU_TIMEOUT:-1150}"; printf '%q ' "$@"; echo ')'; } > $tmp
mv $tmp $Q/todo/$id.job
setsid -f $K/env/kq.sh > /dev/null 2>&1 < /dev/null
while [ ! -f $Q/out/$id.rc ]; do sleep 3; done
cat $Q/out/$id.out; cat $Q/out/$id.err >&2; rc=$(cat $Q/out/$id.rc); rm -f $Q/out/$id.*; exit $rc

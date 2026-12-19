#!/bin/bash
# Pi, inside the GPU lock: runs queued jobs (oldest first) while they fit in 1140 s; each under its own timeout.
K=$HOME/claude-khronos; Q=$K/queue; S=$SECONDS
for j in $(ls $Q/todo/*.job 2>/dev/null | sort); do
  id=$(basename $j .job); T=$(sed -n 's/^T=//p' $j); T=${T:-1150}; [ $T -gt 1140 ] && T=1140
  el=$((SECONDS - S)); [ $el -gt 0 ] && [ $((el + T)) -gt 1140 ] && break
  mv $j $Q/out/$id.run
  ( source $Q/out/$id.run; unset DISPLAY WAYLAND_DISPLAY LD_PRELOAD; source $K/env/drv.sh; echo "KIT $KHR_KIT" >&2
    exec timeout -k 10 $T "${CMD[@]}" ) > $Q/out/$id.out 2> $Q/out/$id.err < /dev/null
  echo $? > $Q/out/$id.rc.new; mv $Q/out/$id.rc.new $Q/out/$id.rc; rm -f $Q/out/$id.run
  echo "$(date +%T) $id rc=$(cat $Q/out/$id.rc) $((SECONDS - S - el))s" >> $Q/log.txt
done

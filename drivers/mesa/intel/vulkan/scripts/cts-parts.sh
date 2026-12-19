#!/bin/bash
# cts-parts.sh VDIR NAME CASEFILE [CASE_TIMEOUT_S]   (on command-mbp)
# A long list as repeated gpurun lock holds of under 20 minutes each: every hold resumes the same
# cts.sh run (CTS_RESUME=1), with a per-case timeout (default 60 s), until the list is done.
# The cooling gap between holds lets other lanes take the lock.
cd ~/claude-intel-vk; v=$1; n=$2; cf=$3; tmo=${4:-60}
first=1
for hold in $(seq 1 200); do
  if [ $first = 1 ]; then r=0; first=0; else r=1; fi
  [ $r = 1 ] && [ ! -s $v/cts-$n.rest ] && break
  bash bin/gpurun.sh 14000 1150 $v/cts-$n.hold$hold.log env CTS_RESUME=$r CTS_CASE_TIMEOUT=$tmo bash bin/cts.sh $v $n $cf > $v/cts-$n.hold$hold.gpurun 2>&1
  tail -1 $v/cts-$n.hold$hold.gpurun | grep -q "abort98\|GPURUN_LOCK_BUSY" && { echo "PARTS_STOP hold $hold: $(tail -1 $v/cts-$n.hold$hold.gpurun)"; break; }
  sleep 20
done
echo "PARTS_DONE $n holds=$hold"

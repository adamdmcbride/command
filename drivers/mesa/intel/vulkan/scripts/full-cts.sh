#!/bin/bash
# full-cts.sh VDIR [CHUNK] : the full dEQP-VK run for HasVK on the Iris 5100 (owner R-0642/R-0687:
# only at the final conformance run). On command-mbp, user deck, from ~/claude-intel-vk.
# Every case in cts/dEQP-VK-cases.txt, split by top-level group into chunks of CHUNK cases
# (default 20000). Each chunk runs through cts-parts.sh: repeated gpurun.sh lock holds under 20 min
# (lock, 95/98 C guard, timeouts), resuming after crashes, with a per-case timeout of 60 s
# (ray_tracing_pipeline, ray_query and acceleration_structures included; they are split the same way).
# Results: VDIR/cts-full-<group>-<n>.*.qpa and VDIR/cts-summary-full.txt. A viewer follows it on the
# screen (show.sh, R-0684). Run it as:  systemd-run --user --unit=claude-intel-vk-full \
#   --working-directory=$HOME/claude-intel-vk /usr/bin/bash $HOME/claude-intel-vk/bin/full-cts.sh v48
# Needs HASVK_RT_PIPELINE=1 for the ray-tracing pipeline extension (set below).
cd ~/claude-intel-vk; v=$1; chunk=${2:-20000}
export HASVK_RT_PIPELINE=1
d=cts/lists/full; mkdir -p $d
sed -n 's/^TEST: //p' cts/dEQP-VK-cases.txt > $d/all.txt
for g in $(cut -d. -f2 $d/all.txt | sort -u); do
  grep "^dEQP-VK\.$g\." $d/all.txt | split -l $chunk -d -a 3 - $d/$g-
done
sum=$v/cts-summary-full.txt
p=$(bash bin/show.sh "FULL dEQP-VK on $v" $sum)
for f in $(ls $d | grep -v '^all.txt$' | sort); do
  n=full-$f
  grep -q "^$n:" $sum 2>/dev/null && continue          # rerunning resumes after finished chunks
  bash bin/cts-parts.sh $v $n $d/$f 60 > $v/parts-$n.txt 2>&1
  bash bin/cts-sum.sh $v $n > $v/cts-$n.sum 2>&1
  echo "$n: $(grep "^CTS" $v/cts-$n.sum | tr "\n" " ") bad=$(grep -c "^BAD" $v/cts-$n.sum) crash=$(grep -c "^CRASH" $v/cts-$n.sum) $(tail -1 $v/parts-$n.txt)" >> $sum
  tail -1 $v/parts-$n.txt | grep -q PARTS_STOP && { echo "FULL_STOPPED at $n" >> $sum; break; }
done
echo FULL_DONE >> $sum
[ -n "$p" ] && [ "$p" != NO_SESSION ] && kill $p

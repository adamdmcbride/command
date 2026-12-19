#!/bin/bash
# Pi: runs ktxvk over every valid KTX2 file of the KTX CTS goldens (+ tests/resources when present),
# in chunks, one locked GPU run per chunk, on the driver KIT selects (next|lane, see scripts/drv.sh).
# Results: ~/claude-khronos/logs/ktxvk-<KIT>/<chunk>.txt + summary. BIN overrides the ktxvk binary.
set -u
K=$HOME/claude-khronos; O=$K/logs/ktxvk-${KIT:-next}; BIN=${BIN:-$K/ktx/ktxvk}; mkdir -p $O; CH=${CHUNK:-500}
S=$K/src/KTX-Software/tests
{ find $S/cts/clitests/golden -name '*.ktx2'; find $S/resources -name '*.ktx' -o -name '*.ktx2' | while read f; do head -c 8 "$f" | grep -q "^version" || echo "$f"; done; } | sort > $O/files.txt
split -l $CH -d $O/files.txt $O/part.
for p in $O/part.*; do
  n=${p##*.}; [ -s $O/$n.txt ] && grep -q '^TOTAL' $O/$n.txt && continue
  GPU_TIMEOUT=1100 $K/env/gpu.sh xargs -a $p $BIN > $O/$n.txt 2> $O/$n.err
done
cat $O/[0-9]*.txt | grep -E '^(PASS|FAIL|UNSUPPORTED)' > $O/all.txt
echo "files $(wc -l < $O/files.txt) PASS $(grep -c ^PASS $O/all.txt) FAIL $(grep -c ^FAIL $O/all.txt) UNSUPPORTED $(grep -c ^UNSUPPORTED $O/all.txt)" | tee $O/summary.txt

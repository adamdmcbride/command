#!/bin/bash
# testMockDrm with and without 0006's DrmPlane change. The mock replaces libdrm's KMS calls;
# the test opens a DRM primary node as a non-master client only for gbm, and sets no mode.
set -u; cd "$(dirname "$0")"
export HOME=$PWD/home XDG_RUNTIME_DIR=$PWD/xdg QT_QPA_PLATFORM=offscreen LANG=C.UTF-8
rm -rf home xdg; mkdir -p home; mkdir -m 700 xdg
echo "$(command-fan-max status)" | tee ab.txt
for t in stock fixed; do for f in testFramebufferRelease ""; do
  LD_LIBRARY_PATH=$PWD/$t timeout 120 $PWD/$t/testMockDrm $f > $t.${f:-all}.log 2>&1
  echo "$t ${f:-all} rc=$? $(grep -E '^Totals' $t.${f:-all}.log) $(grep -E '^(FAIL!|SKIP)' $t.${f:-all}.log | cut -c1-120 | tr '\n' ' ')" | tee -a ab.txt
done; done
echo "$(command-fan-max status)" | tee -a ab.txt

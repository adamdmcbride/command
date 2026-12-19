#!/bin/bash
# Mac (inside mac-gpu.sh): run OpenCL-CTS binaries against a rusticl-on-crocus kit (KIT).
#   KIT=~/claude-intel-gl/cld4 cts-run.sh TAG "binary args..." ["binary args..." ...]
# Each entry runs with its own timeout (PER, default 900 s); full output in logs/cts/TAG/<n>.log.
# Prints one line per entry: the CTS summary ("PASSED n of m" / failing sub-test names) and rc.
set -u
TAG=${1:?tag}; shift
O=$HOME/claude-intel-gl/logs/cts/$TAG; mkdir -p $O
. $HOME/claude-intel-gl/scripts/kit-env.sh
export RUSTICL_ENABLE=crocus OCL_ICD_VENDORS=$KIT/etc/OpenCL/vendors RUSTICL_FEATURES=${RUSTICL_FEATURES:-fp64}
export HOME=$HOME/claude-intel-gl/home
cd $HOME/../cts-bin
i=0
for e in "$@"; do i=$((i+1))
  set -- $e; b=$1; shift
  L=$O/$i-$b.log
  s=$(date +%s); timeout ${PER:-900} ./$b "$@" > $L 2>&1; rc=$?
  sum=$(grep -E "PASSED [0-9]+ of [0-9]+|FAILED [0-9]+ of [0-9]+|^PASSED test\.|^FAILED test\." $L | tail -1)
  nf=$(grep -cE "FAILED\.?$|FAILED test" $L)
  echo "CTS $b $* | rc=$rc secs=$(( $(date +%s) - s )) | ${sum:-no summary} | failed-lines=$nf"
  grep -E "FAILED" $L | grep -vE "^(PASSED|FAILED) [0-9]+ of" | head -8 | sed 's/^/    /'
done

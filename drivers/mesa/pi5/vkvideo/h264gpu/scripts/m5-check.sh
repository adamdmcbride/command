#!/bin/bash
# From this Mac: decodes clips with h264gpu on the M5 guest's lavapipe (Mesa
# 25.0.7, unpacked by av1gpu, read-only here) and compares every frame's
# MD5 (Y+U+V, Y, U, V) with the stock FFmpeg reference. One decode at a time.
#   m5-check.sh [h264gpu options] clip...   (names from t/clips or t/conf)
set -euo pipefail
ssh m5 "cd ~/Developer/command-build/command-os && builder/guest bash -c '
G=/mnt/command-os/work/claude-vkvideo/h264gpu
L=/mnt/command-os/work/claude-vkvideo/av1gpu/lvp
a=\$(free -g | awk \"/^Mem:/{print \\\$7}\"); [ \"\${a:-0}\" -ge 3 ] || { echo low memory; exit 3; }
export LD_LIBRARY_PATH=\$L/root/usr/lib/aarch64-linux-gnu VK_DRIVER_FILES=\$L/lvp.json VK_ICD_FILENAMES=\$L/lvp.json HOME=\$G/home LP_NUM_THREADS=4
mkdir -p \$G/home \$G/t/out
opts=\"\"; clips=\"\"
for x in $*; do case \$x in -*|[0-9]*) opts=\"\$opts \$x\";; *) clips=\"\$clips \$x\";; esac; done
for c in \$clips; do
  f=\$G/t/clips/\$c.264; r=\$G/t/ref/\$c.md5
  [ -f \$f ] || { f=\$G/t/conf/\$c.bs; r=\$G/t/conf/\$c.md5; }
  timeout -k 10 900 \$G/build/h264gpu --spv \$G/spv --md5 \$opts \$f > \$G/t/out/\$c.out 2> \$G/t/out/\$c.err; rc=\$?
  grep -E \"^(RESULT|CPU|GPU|STAGES)\" \$G/t/out/\$c.out | sed \"s/^/  /\"; grep -E \"UNSUPP|ERROR|rror\" \$G/t/out/\$c.err | head -3
  grep ^frame \$G/t/out/\$c.out > \$G/t/out/\$c.md5 || true
  n=\$(wc -l < \$G/t/out/\$c.md5); nr=\$(wc -l < \$r)
  if [ \$n -gt 0 ] && [ \$n -eq \$nr ] && cmp -s \$G/t/out/\$c.md5 \$r; then echo \"BITEXACT \$c frames=\$n rc=\$rc\";
  else echo \"MISMATCH \$c frames=\$n/\$nr rc=\$rc\"; diff \$r \$G/t/out/\$c.md5 | head -4; fi
done
'"

#!/bin/bash
# From this Mac: runs av1gpu on the M5 guest with Mesa lavapipe (CPU Vulkan,
# Debian trixie mesa-vulkan-drivers 25.0.7 unpacked under lvp/root, nothing
# installed) and compares per-frame MD5 with dav1d's. For host-side debugging
# without the Pi GPU lock; results that count are the Pi runs.
#   m5-lvp-check.sh [av1gpu options] clip...   (clip names from t/clips, t/ref)
set -euo pipefail
ssh m5 "cd ~/Developer/command-build/command-os && builder/guest bash -c '
G=/mnt/command-os/work/claude-vkvideo/av1gpu
a=\$(free -g | awk \"/^Mem:/{print \\\$7}\"); [ \"\${a:-0}\" -ge 3 ] || { echo low memory; exit 3; }
export LD_LIBRARY_PATH=\$G/lvp/root/usr/lib/aarch64-linux-gnu VK_DRIVER_FILES=\$G/lvp/lvp.json VK_ICD_FILENAMES=\$G/lvp/lvp.json HOME=\$G/home LP_NUM_THREADS=4
mkdir -p \$G/home \$G/t/out
opts=\"\"; clips=\"\"
for x in $*; do case \$x in -*|[0-9]*) opts=\"\$opts \$x\";; *) clips=\"\$clips \$x\";; esac; done
for c in \$clips; do
  f=\$G/t/clips/\$c.ivf; [ -f \$f ] || f=\$G/t/bbb/\$c.ivf
  timeout -k 10 900 \$G/build/av1gpu --spv \$G/t/spv --md5 \$opts \$f > \$G/t/out/\$c.out 2> \$G/t/out/\$c.err; rc=\$?
  grep -E \"^(RESULT|CPU|GPU)\" \$G/t/out/\$c.out; tail -4 \$G/t/out/\$c.err
  grep ^frame \$G/t/out/\$c.out > \$G/t/out/\$c.md5 || true
  n=\$(wc -l < \$G/t/out/\$c.md5)
  if [ \$n -gt 0 ] && cmp -s \$G/t/out/\$c.md5 <(head -n \$n \$G/t/ref/\$c.md5); then echo \"BITEXACT \$c frames=\$n rc=\$rc\"; else echo \"MISMATCH \$c frames=\$n rc=\$rc\"; diff <(head -n \$n \$G/t/ref/\$c.md5) \$G/t/out/\$c.md5 | head -4; fi
done
'"

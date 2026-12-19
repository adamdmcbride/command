#!/bin/bash
# Same-code proof (used for 0071): QPU code of every Q2RTX shader from kit $1 (before) vs $2 (after), and spvcomp ms, 3 runs each.
A=$1; B=$2; cd ~/Developer/command-build/command-os
for K in $A $B; do
  builder/guest env DBG="V3D_DEBUG=qpu" SPVCOMP_RT=1 SPVCOMP_DIR=/mnt/command-os/work/claude-vk14/q2spv SHOWERR=1 ERRMAX=1000000000 bash /mnt/command-os/work/claude-vk14/shim.sh $K spvcomp 2>&1 | grep -vE "ms=|^SPVCOMP|^VERDICT|rc=|^\+|seconds|elapsed" > /tmp/qpu-$K.txt
  echo "$K qpu lines $(wc -l < /tmp/qpu-$K.txt) sha $(sha256sum < /tmp/qpu-$K.txt | cut -c1-16)"
done
cmp -s /tmp/qpu-$A.txt /tmp/qpu-$B.txt && echo "QPU IDENTICAL" || { echo "QPU DIFFER"; diff /tmp/qpu-$A.txt /tmp/qpu-$B.txt | head -20; }
rm -f /tmp/qpu-$A.txt /tmp/qpu-$B.txt
for r in 1 2 3; do for K in $A $B; do
  builder/guest env SPVCOMP_RT=1 SPVCOMP_DIR=/mnt/command-os/work/claude-vk14/q2heavy SHOWERR=1 ERRMAX=100000000 bash /mnt/command-os/work/claude-vk14/shim.sh $K spvcomp 2>&1 | grep "^SPVCOMP" | sed "s/^/run$r $K /"
done; done

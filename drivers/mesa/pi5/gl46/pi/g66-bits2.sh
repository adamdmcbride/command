#!/bin/bash
# Round 2: bit 4 with each spare bit, bits 2/3 (7.1 transfer func field), and LDR cases with bit 4.
cd ~/claude-gl46
d0=$(dmesg | grep -c "Resetting GPU")
run() { o=ve/out-g66b-$(echo "$2" | tr ":," "__"); V3D_ASTC_TEX_OR=$2 ./ve/run-ve.sh g66/kit ve/$1 $o
  echo "$1 $2: $(tail -2 $o/ve.out | tr "\n" " ") bad-masks: $(grep -o "blocks(ve,n,n,ve)=[01]*" $o/ve.out | sort | uniq -c | tr "\n" " ")"; }
for m in 0:0x10,1:0x02000000 0:0x10,4:0x20 0:0x10,5:0x40000000 0:0x10,5:0x80000000 0:0x04 0:0x08 0:0x0c 0:0x14 0:0x1c; do run cases-hdr.bin $m; done
run cases.bin 0:0x10
echo "new GPU resets: $(( $(dmesg | grep -c "Resetting GPU") - d0 ))"

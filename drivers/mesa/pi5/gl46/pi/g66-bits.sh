#!/bin/bash
# HDR ASTC hardware bit probe: astcve on the 24 HDR cases with texture-state bits ORed in by the
# debug-only 9005 kit (V3D_ASTC_TEX_OR=word:mask). Bit 4 is the 4.x AHDR bit; 57/133/190/191 are
# the 7.1 spare bits.
cd ~/claude-gl46
for m in none 0:0x10 1:0x02000000 4:0x20 5:0x40000000 5:0x80000000; do
  o=ve/out-g66-$(echo $m | tr ":" "_")
  if [ $m = none ]; then ./ve/run-ve.sh g66/kit ve/cases-hdr.bin $o
  else V3D_ASTC_TEX_OR=$m ./ve/run-ve.sh g66/kit ve/cases-hdr.bin $o; fi
  echo "$m: $(grep -c "^PASS\|pass" $o/ve.out) pass lines; $(tail -2 $o/ve.out | tr "\n" " ")"
  dmesg 2>/dev/null | tail -2 | grep -i "v3d\|reset" && echo "dmesg above after $m"
done > g66-bits.txt 2>&1
echo done > g66-bits-done

#!/bin/bash
# g80 on the Pi GPU, one lock hold: probe, astcve LDR/HDR/unorm8 (with the perf supergroup patch).
# hardware probe on the 9006 debug kit (g73). Fan state before each step.
cd ~/claude-gl46
fan() { echo "[$1] $(command-fan-max status)" >> g80-fan.txt; }
: > g80-fan.txt
fan probe;  ./pi-probe.sh g80/kit out-g80 > out-g80.log 2>&1
fan ve;     ./ve/run-ve-u8.sh g80/kit ve/cases.bin ve/out-g80
fan vehdr;  ./ve/run-ve-u8.sh g80/kit ve/cases-hdr.bin ve/out-g80-hdr
fan veu8;   ./ve/run-ve-u8.sh g80/kit ve/cases-u8.bin ve/out-g80-u8
fan end
echo done > g80-done

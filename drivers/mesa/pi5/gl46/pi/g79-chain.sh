#!/bin/bash
# g79 on the Pi GPU, one lock hold: probe, astcve LDR/HDR/unorm8, then the stencil-reference
# hardware probe on the 9006 debug kit (g73). Fan state before each step.
cd ~/claude-gl46
fan() { echo "[$1] $(command-fan-max status)" >> g79-fan.txt; }
: > g79-fan.txt
fan probe;  ./pi-probe.sh g79/kit out-g79 > out-g79.log 2>&1
fan ve;     ./ve/run-ve-u8.sh g79/kit ve/cases.bin ve/out-g79
fan vehdr;  ./ve/run-ve-u8.sh g79/kit ve/cases-hdr.bin ve/out-g79-hdr
fan veu8;   ./ve/run-ve-u8.sh g79/kit ve/cases-u8.bin ve/out-g79-u8
fan stx2
kit=$PWD/g73/kit; o=$PWD/stx2; mkdir -p $o/home
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > $o/egl.json
for v in "" "V3D_STENCIL_FIRST=1" "V3D_STENCIL_SPEC=0x90" "V3D_STENCIL_FIRST=1 V3D_STENCIL_SPEC=0x98"; do
  echo "== [$v]" >> stx2.txt
  env HOME=$o/home __EGL_VENDOR_LIBRARY_FILENAMES=$o/egl.json LD_LIBRARY_PATH=$kit MESA_SHADER_CACHE_DISABLE=true V3D_STENCIL_EXPORT=1 $v \
    timeout 60 g73/kit/stencilx2 0x37 0x3737 0x373737 0x37373737 0x3700 0x370000 0x37000000 0x11 >> stx2.txt 2>&1
done
fan end
echo done > g79-done

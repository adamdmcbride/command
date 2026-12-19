#!/bin/bash
# Pi (real GPU, short): runs the standards probes against a private GL kit.
# Probes are built on the Pi: g++ -O1 -std=c++17 probes/NAME.cpp -o bin/NAME -lEGL -lGLESv2 (vaegl/memobj need more libs).
#   pi-probes.sh KITDIR OUT     KITDIR has libEGL_mesa.so.0.0.0, libgallium-*.so, libgbm.so.1.0.0
set -u
kit=$(cd "$1" && pwd); out=$2; mkdir -p "$out"; P=$HOME/claude-standards
t=$(mktemp -d /tmp/cstd-probe-XXXX); trap 'rm -rf $t' EXIT
ln -s $kit/libEGL_mesa.so.0.0.0 $t/libEGL_mesa.so.0; ln -s $kit/libgallium-27.0.0-devel.so $t/; ln -s $kit/libgbm.so.1.0.0 $t/libgbm.so.1
printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/libEGL_mesa.so.0"}}\n' $t > $t/egl.json
# Fan: the caller wraps this script in command-fan-max.
E="env HOME=$t MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$t/egl.json LD_LIBRARY_PATH=$t"
timeout 30 $E $P/bin/extlist > $out/extlist.txt 2>&1; grep VERSION $out/extlist.txt
# GL_EXT_memory_object: v3dv exports, GL imports (needs the kit's Vulkan ICD too).
if test -x $P/bin/memobj && test -e $kit/icd.json; then
  timeout 60 $E VK_DRIVER_FILES=$kit/icd.json $P/bin/memobj > $out/memobj.txt 2>&1; echo "memobj rc=$?"; grep -E "^(EXT|RESULT)" $out/memobj.txt
fi
: > $out/tesscount.txt
for v in const uniform ubo attr; do for m in triangles quads isolines; do for p in fill point; do for x in noxfb xfb; do for r in raster discard; do
  timeout 20 $E $P/bin/tesscount $v $m $p $x $r 2>&1 | grep -E "RESULT|CHECK|COMPILE|LINK" >> $out/tesscount.txt || echo "NORESULT $v $m $p $x $r" >> $out/tesscount.txt
done; done; done; done; done
echo "tesscount zero=$(grep -c 'generated=0 ' $out/tesscount.txt) rows=$(wc -l < $out/tesscount.txt)"
: > $out/msinterp.txt
for s in 4 2 1; do for m in pos sample at_sample at_offset sample_check id; do
  timeout 20 $E $P/bin/msinterp $s $m >> $out/msinterp.txt 2>&1 || echo "FAILRUN $s $m rc=$?" >> $out/msinterp.txt
done; done
grep -E "^RESULT|FAIL" $out/msinterp.txt | head -30
timeout 20 $E $P/bin/msrtt > $out/msrtt.txt 2>&1; cat $out/msrtt.txt
[ -x $P/bin/esext ] && { timeout 20 $E $P/bin/esext > $out/esext.txt 2>&1; grep -E 'FAIL|RESULT' $out/esext.txt | head -8; }
[ -x $P/bin/tessmulti ] && { timeout 60 $E $P/bin/tessmulti > $out/tessmulti.txt 2>&1; grep -E 'bad=[1-9]|RESULT' $out/tessmulti.txt | head -12; }
[ -x $P/bin/snorm ] && { timeout 20 $E $P/bin/snorm > $out/snorm.txt 2>&1; grep -E 'FAIL|RESULT' $out/snorm.txt | head -12; }
[ -x $P/bin/mvprobe ] && { timeout 20 $E $P/bin/mvprobe > $out/mvprobe.txt 2>&1; grep RESULT $out/mvprobe.txt || tail -3 $out/mvprobe.txt; }
# cl_khr_gl_sharing: rusticl kit from ~/claude-standards/kit-cl with the same EGL kit.
mkdir -p $t/icd; echo "${CLKIT:-$P/kit-cl}/libRusticlOpenCL.so.1" > $t/icd/rusticl.icd
timeout 60 env HOME=$t MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$t/egl.json OCL_ICD_VENDORS=$t/icd \
  LD_LIBRARY_PATH=$t:${CLKIT:-$P/kit-cl} $P/bin/clgl > $out/clgl.txt 2>&1; echo "clgl rc=$?"; tail -3 $out/clgl.txt

#!/bin/bash
# Mac: with/without comparison of the Vulkan lane's shared ELK patches on crocus GL.
# For kit A (lane patches only) and kit B (all): glprobe results, and every shader's
# assembly (INTEL_DEBUG=vs,tcs,tes,gs,fs,cs) for the same probe run; then a diff of the two.
# One GPU run per kit through mac-gpu.sh.  Output in logs/ab-<A|B>.{run,asm}.txt and logs/ab.diff
set -u
cd $HOME/claude-intel-gl
# the Mac's expat lacks XML_GetCurrentLineNumber64 (INTEL_DEBUG decoders): use the CL kit's copy
A=${A:-kit-glA}; B=${B:-kit-glB}
for v in A B; do [ -e ${!v}/lib/libexpat.so.1 ] || cp ${CLX:-cld6}/lib/libexpat.so.1 ${!v}/lib/; done
for v in ${ABSIDES-A B}; do
  KIT=$HOME/claude-intel-gl/${!v} scripts/mac-gpu.sh 300 logs/ab-$v.temp \
    env MESA_SHADER_CACHE_DISABLE=1 INTEL_DEBUG=vs,tcs,tes,gs,fs,cs,color=never scripts/gl-run.sh ${BIN:-bin}/glprobe > logs/ab-$v.raw 2>&1
  grep -E '^(PASS|FAIL|RESULT|GL |MACGPU|  )' logs/ab-$v.raw | grep -v '^   ' > logs/ab-$v.run.txt
  # assembly only: drop addresses-free lines are kept as printed; strip the blake3/src_hash ids
  sed -E 's/\(blake3 [0-9a-f]+\)//; s/src_hash 0x[0-9a-f]+//' logs/ab-$v.raw | grep -vE '^(MACGPU|PASS|FAIL|RESULT)' > logs/ab-$v.asm.txt
  echo "== $v"; cat logs/ab-$v.run.txt
done
[ -n "${ABSIDES-A B}" ] && diff logs/ab-A.asm.txt logs/ab-B.asm.txt > logs/ab.diff; echo "asm diff lines: $(grep -c '^[<>]' logs/ab.diff)"
# OpenCL side (optional): CLA/CLB kits, clprobe image with the compute assembly
if [ -n "${CLA:-}" ]; then
  for v in CLA CLB; do
    KIT=$HOME/claude-intel-gl/${!v} scripts/mac-gpu.sh 200 logs/ab-$v.temp \
      env MESA_SHADER_CACHE_DISABLE=1 INTEL_DEBUG=cs,color=never scripts/cl-run.sh ${BIN:-bin}/clprobe image manyimages > logs/ab-$v.raw 2>&1
    grep -E '^(PASS|FAIL|RESULT)' logs/ab-$v.raw; echo "== $v"
    sed -E 's/\(blake3 [0-9a-f]+\)//; s/src_hash 0x[0-9a-f]+//' logs/ab-$v.raw | grep -vE '^(MACGPU|PASS|FAIL|RESULT)' > logs/ab-$v.asm.txt
  done
  diff logs/ab-CLA.asm.txt logs/ab-CLB.asm.txt > logs/ab-cl.diff; echo "cl asm diff lines: $(grep -c '^[<>]' logs/ab-cl.diff)"
fi

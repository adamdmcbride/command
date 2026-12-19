#!/bin/bash
# M5 guest: stage the rusticl-on-crocus OpenCL kit: libRusticlOpenCL + the shared-library closure
# from Codex's verified amd64 capsule (Debian trixie LLVM 19.1.7 etc.), minus what Command OS
# itself provides (glibc, libstdc++, libgcc_s, libdrm, zlib, zstd, expat, elf, ffi8, tinfo, gomp).
# libedit2/libz3-4/libxml2/libicu76 are not in the capsule: ship-cl-extras.sh takes them on the Mac
# from Codex's verified OpenCL kit pack (same Debian trixie amd64 packages), with checksums.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; C=$W/capsule; B=$W/${B:-cl64}; K=$W/${KIT:-clkit}/opt/command-os/intel-gl
rm -rf $W/${KIT:-clkit}; mkdir -p $K/lib $K/etc/OpenCL/vendors
cp -L $B/src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0 $K/lib/libRusticlOpenCL.so.1
echo libRusticlOpenCL.so.1 > $K/etc/OpenCL/vendors/rusticl-crocus.icd
# libexpat stays in the kit: the Mac's expat 2.8.2 (soname 1.12.2) lacks XML_GetCurrentLineNumber64,
# which the Intel batch decoder (INTEL_DEBUG=bat) resolves; the capsule ships 1.13.0.
SYS="libc.so.6 libm.so.6 libdl.so.2 libpthread.so.0 librt.so.1 ld-linux-x86-64.so.2 libstdc++.so.6 libgcc_s.so.1
 libdrm.so.2 libz.so.1 libzstd.so.1 libelf.so.1 libffi.so.8 libtinfo.so.6 libgomp.so.1 libmvec.so.1"; SYS=$(echo $SYS)
DIRS="$C/sys64/usr/lib/x86_64-linux-gnu $C/sys64/usr/lib/llvm-19/lib $C/sys64/lib/x86_64-linux-gnu"
todo="$K/lib/libRusticlOpenCL.so.1"; seen=""
while [ -n "$todo" ]; do set -- $todo; f=$1; shift; todo="$*"
  for n in $(x86_64-linux-gnu-readelf -d $f | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'); do
    case " $SYS $seen " in *" $n "*) continue;; esac; seen="$seen $n"; hit=""
    for d in $DIRS; do [ -e $d/$n ] && { hit=$d/$n; break; }; done
    [ -n "$hit" ] || { echo "MISSING $n (needed by $(basename $f))"; continue; }
    cp -L $hit $K/lib/$n; todo="$todo $K/lib/$n"; done; done
(cd $K && find . -type f | sort | xargs sha256sum) > $W/${KIT:-clkit}.sums
du -sh $K; wc -l < $W/${KIT:-clkit}.sums; ls $K/lib

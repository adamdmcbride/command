#!/bin/bash
# Guest: g++ -fsyntax-only of the C++ video units against the patched tree + v20's generated headers.
# Run in the M5 guest: srcchk/mesa-main holds the patched Mesa tree (rsync of src/broadcom/vulkan
# on top of a vkvideo.sh source tree); GENRUN names a GEN=1 build (gen-headers.tar.zst +
# compile_commands.json). Usage: cxxchk.sh FILE.cpp...   Logs: /tmp/cxx-FILE.log
set -u
W=/mnt/command-os/work; R=$W/claude-vkvideo; C=$R/srcchk; orig=$W/gl27-1216.6Rx9HcBx
mkdir -p $C/build && cd $C/build
mkdir -p $C/inc; for h in $orig/sdk/usr/include/xf86drm*.h; do ln -sf $h $C/inc/; done
test -e .unpacked || { zstd -dc $R/${GENRUN:-v20}/gen-headers.tar.zst | tar -xf - && touch .unpacked; }
cmd=$(python3 -I -c "
import json,shlex;d=json.load(open('$R/${GENRUN:-v20}/compile_commands.json'))
e=[e for e in d if e['file'].endswith('v3dv_video.c')][0]
a=shlex.split(e['command'])
out=[]; skip=False
for x in a[1:]:
  if skip: skip=False; continue
  if x in ('-o','-c','-MF','-MQ'): skip=True; continue
  if x.startswith('-std=') or x.endswith('.c') or x=='-MD': continue
  if x.startswith('-Werror=') and x[8:] in ('implicit-function-declaration','missing-prototypes','incompatible-pointer-types','int-conversion','declaration-after-statement','strict-prototypes','old-style-definition'):
    continue
  if x in ('-Wmissing-prototypes','-Wstrict-prototypes','-Wdeclaration-after-statement','-Wimplicit-function-declaration','-Wold-style-definition'): continue
  out.append(x.replace('../mesa-main','$C/mesa-main').replace('/usr/include/libdrm','$orig/sdk/usr/include/libdrm'))
print(' '.join(shlex.quote(x) for x in out))")
rc=0
for f in "$@"; do
  eval g++ -std=c++17 -fsyntax-only $cmd -I$C/inc -I$orig/sdk/usr/include/libdrm $C/mesa-main/src/broadcom/vulkan/$f 2>&1 > /tmp/cxx-$f.log 2>&1; grep -v "not valid for C++" /tmp/cxx-$f.log | grep -B${B:-0} -E "error|warning" | head -${N:-40}
done

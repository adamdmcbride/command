#!/bin/bash
# Guest: gcc -fsyntax-only of patched v3dv C files with v20's compile flags.
set -u
W=/mnt/command-os/work; R=$W/claude-vkvideo; C=$R/srcchk; orig=$W/gl27-1216.6Rx9HcBx
cd $C/build
for f in "$@"; do
cmd=$(python3 -I -c "
import json,shlex,sys;d=json.load(open('$R/${GENRUN:-v20}/compile_commands.json'))
e=[e for e in d if e['file'].endswith('/$f')][0]
a=shlex.split(e['command']); out=[]; skip=False
for x in a[1:]:
  if skip: skip=False; continue
  if x in ('-o','-c','-MF','-MQ'): skip=True; continue
  if x.endswith('.c') or x=='-MD': continue
  out.append(x.replace('../mesa-main','$C/mesa-main').replace('/usr/include/libdrm','$orig/sdk/usr/include/libdrm'))
print(' '.join(shlex.quote(x) for x in out))")
eval gcc -fsyntax-only $cmd -I$C/inc -idirafter $orig/sdk/usr/include $C/mesa-main/src/broadcom/vulkan/$f > /tmp/cc-$f.log 2>&1; echo "$f rc=$?"; grep -E "error|warning" /tmp/cc-$f.log | head -${N:-20}
done

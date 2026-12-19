#!/bin/bash
# Builds patches/r14-hevc: Raspberry Pi HEVC stateless V4L2 decoder (rpi-hevc-dec) and its bcm2712 DT node.
# usage (builder VM): make-r14-hevc-patch.sh <valve src at r13 state> <pi linux-source-6.18> <out dir>
set -euo pipefail
V=$(realpath "$1"); P=$(realpath "$2"); OUT=$(realpath -m "$3"); W=$(mktemp -d)
d=drivers/media/platform/raspberrypi
edit=($d/Kconfig $d/Makefile arch/arm64/boot/dts/broadcom/bcm2712.dtsi include/uapi/linux/videodev2.h drivers/media/v4l2-core/v4l2-ioctl.c)
for f in "${edit[@]}"; do mkdir -p "$W/a/$(dirname $f)" "$W/b/$(dirname $f)"; cp "$V/$f" "$W/a/$f"; cp "$V/$f" "$W/b/$f"; done
mkdir -p "$W/b/$d/hevc_dec"; cp "$P/$d/hevc_dec/"* "$W/b/$d/hevc_dec/"
python3 - "$W/b" <<'P'
import sys
B=sys.argv[1]; d='drivers/media/platform/raspberrypi'
rd=lambda f:open(f).read()
k=B+'/'+d+'/Kconfig'; s=rd(k); open(k,'w').write(s.rstrip('\n')+'\nsource "drivers/media/platform/raspberrypi/hevc_dec/Kconfig"\n')
m=B+'/'+d+'/Makefile'; s=rd(m); open(m,'w').write(s.rstrip('\n')+'\nobj-y += hevc_dec/\n')
f=B+'/arch/arm64/boot/dts/broadcom/bcm2712.dtsi'; s=rd(f)
a='\t\tisp: isp@1000880000  {'
assert s.count(a)==1
node='''\t\thevc_dec: codec@1000800000 {
\t\t\tcompatible = "brcm,bcm2712-hevc-dec", "raspberrypi,hevc-dec";
\t\t\treg = <0x10 0x00800000  0x0 0x10000>, /* HEVC */
\t\t\t      <0x10 0x00840000  0x0 0x1000>;  /* INTC */
\t\t\treg-names = "hevc", "intc";
\t\t\tinterrupts = <GIC_SPI 98 IRQ_TYPE_LEVEL_HIGH>;
\t\t\tclocks = <&firmware_clocks 11>;
\t\t\tclock-names = "hevc";
\t\t};

'''
open(f,'w').write(s.replace(a,node+a,1))
P
python3 "$(dirname "$(realpath "$0")")/r14-hevc-fixups.py" "$W/b"
mkdir -p "$OUT"; rm -f "$OUT"/*.patch
( cd "$W"; for f in "${edit[@]}"; do diff -u a/$f b/$f || true; done > "$OUT/0001-rpi-hevc-dec.patch"
  for f in $(cd b; find $d/hevc_dec -type f | sort); do { diff -uN /dev/null b/$f || true; } | sed "1s#.*#--- /dev/null#"; done >> "$OUT/0001-rpi-hevc-dec.patch" )
rm -rf "$W"; wc -l "$OUT/0001-rpi-hevc-dec.patch"

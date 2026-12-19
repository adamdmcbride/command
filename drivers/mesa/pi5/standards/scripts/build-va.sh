#!/bin/bash
# M5 guest: builds the VA-API v4l2-request driver (libva-v4l2_request, GPL-3.0, sofus13 fork of
# bootlin/megi's driver, tag 1.3 cfe6c2a) for the Pi 5 HEVC decoder, plus vainfo, into kit-va/.
# Debian trixie libva/libdrm headers unpacked privately; the Raspberry Pi SAND128 V4L2 fourccs are
# defined on the command line (they are not in mainline uapi headers yet).
set -euo pipefail
R=/mnt/command-os/work/claude-standards; D=$R/vadeps; S=$R/src/libva-v4l2_request
mkdir -p $D/debs $D/root
cd $D/debs
for p in libva-dev libva2 libva-drm2 libva-x11-2 libva-wayland2 libva-glx2 vainfo libdrm-dev libdrm2 linux-libc-dev; do
  ls ${p}_*.deb >/dev/null 2>&1 || apt-get download $p >/dev/null
done
for f in *.deb; do dpkg-deb --fsys-tarfile $f | tar -x -P --skip-old-files -C $D/root; done
sha256sum *.deb > $D/debs.sha
test -d $S || { git clone -q https://github.com/sofus13/libva-v4l2_request $S; git -C $S checkout -q cfe6c2a; }
git -C $S rev-parse --short HEAD
git -C $S checkout -q -- . && rm -f $S/src/tfu_sand.h $S/src/tfu_sand.cpp && git -C $S apply --whitespace=error-all $R/va-sand128.patch && echo "APPLIED va-sand128.patch $(sha256sum < $R/va-sand128.patch | cut -c1-12)" && git -C $S apply $R/va-tfu.patch && echo "APPLIED va-tfu.patch $(sha256sum < $R/va-tfu.patch | cut -c1-12)"
U=$D/root/usr; A=aarch64-linux-gnu
# Raspberry Pi SAND128 V4L2 formats (rpi-hevc-dec capture formats 'Nc12' 'Nc30' 'NC12' 'NC30')
cat > $D/rpi-fourcc.h <<'H'
#include <linux/videodev2.h>
#define V4L2_PIX_FMT_NV12MT_COL128 v4l2_fourcc('N', 'c', '1', '2')
#define V4L2_PIX_FMT_NV12MT_10_COL128 v4l2_fourcc('N', 'c', '3', '0')
#define V4L2_PIX_FMT_NV12_COL128 v4l2_fourcc('N', 'C', '1', '2')
#define V4L2_PIX_FMT_NV12_10_COL128 v4l2_fourcc('N', 'C', '3', '0')
H
export R D S U A W=/mnt/command-os/work
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail
sh=/tmp/cstd-va-$$; mkdir -p $sh && mount -t tmpfs -o size=64m tmpfs $sh; mkdir $sh/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$W/gl27-1216.6Rx9HcBx/sdk/usr:/usr,upperdir=$sh/up,workdir=$sh/work" $sh/usr
mount --bind $sh/usr /usr
export PKG_CONFIG_LIBDIR=$U/lib/$A/pkgconfig:$U/share/pkgconfig PKG_CONFIG_SYSROOT_DIR=$D/root HOME=$R/home
rm -rf /tmp/va-build
CFLAGS="-isystem $U/include -I$U/include/libdrm -include $D/rpi-fourcc.h" LDFLAGS="-L$U/lib/$A -Wl,-rpath-link,$U/lib/$A" \
  meson setup /tmp/va-build $S -Dbuildtype=release -Ddriverdir=/unused > $R/va-setup.log 2>&1 || { tail -30 $R/va-setup.log; exit 1; }
grep -i 'kernel supports\|Has member' $R/va-setup.log || :
ninja -C /tmp/va-build > $R/va-build.log 2>&1 || { grep -E 'error|FAILED|warning' $R/va-build.log | head -20; exit 1; }
K=$R/kit-va; rm -rf $K; mkdir -p $K/dri
cp /tmp/va-build/src/v4l2_request_drv_video.so $K/dri/
IN
K=$R/kit-va
cp $U/bin/vainfo $K/
cp -L $U/lib/$A/libva.so.2 $U/lib/$A/libva-drm.so.2 $K/
(cd $K; sha256sum dri/* vainfo lib* > SHA256SUMS; cat SHA256SUMS)

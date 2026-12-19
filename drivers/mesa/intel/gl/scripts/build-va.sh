#!/bin/bash
# M5 guest: cross-build libva, libva-utils and intel-vaapi-driver (irql-notlessorequal fork, the one
# Arch ships as libva-intel-driver) for x86_64 into $P, then pack a kit at $W/va-stage.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; S=$W/src; P=$W/va-prefix; B=${VABUILD:-$W/va-build}  # VABUILD=/var/tmp/...: guest-local build dir (meson's clock-skew check fails on the shared mount)
H=/var/tmp/intel74/mbp/hardware/hasvk; SR=$H/m27/glsys64
export PATH=$H/host/usr/bin:$PATH PYTHONPATH=$H/host/usr/lib/python3/dist-packages
X=$W/cross-va.ini
cat > $X <<INI
[binaries]
c = 'x86_64-linux-gnu-gcc'
cpp = 'x86_64-linux-gnu-g++'
ar = 'x86_64-linux-gnu-ar'
strip = 'x86_64-linux-gnu-strip'
pkg-config = 'pkg-config'
[properties]
needs_exe_wrapper = true
pkg_config_libdir = ['$P/lib/pkgconfig','$SR/usr/lib/x86_64-linux-gnu/pkgconfig','$SR/usr/share/pkgconfig']
[host_machine]
system='linux'
cpu_family='x86_64'
cpu='x86_64'
endian='little'
[built-in options]
c_args=['-march=haswell','-O2','-isystem','$SR/usr/include/x86_64-linux-gnu','-isystem','$SR/usr/include']
cpp_args=['-march=haswell','-O2','-isystem','$SR/usr/include/x86_64-linux-gnu','-isystem','$SR/usr/include']
c_link_args=['-L$P/lib','-L$SR/usr/lib/x86_64-linux-gnu','-Wl,-rpath-link,$SR/usr/lib/x86_64-linux-gnu','-Wl,-rpath-link,$P/lib']
cpp_link_args=['-L$P/lib','-L$SR/usr/lib/x86_64-linux-gnu','-Wl,-rpath-link,$SR/usr/lib/x86_64-linux-gnu','-Wl,-rpath-link,$P/lib']
INI
# pkg-config must rewrite the sysroot's /usr paths but not $P's absolute ones: use a wrapper.
mkdir -p $W/bin; cat > $W/bin/pkg-config <<PC
#!/bin/sh
exec /usr/bin/pkg-config --define-variable=prefix_unused=1 "\$@" | sed -e 's# -I/usr/include# -I$SR/usr/include#g' -e 's# -L/usr/lib# -L$SR/usr/lib#g' -e 's#^-I/usr/include#-I$SR/usr/include#' -e 's#^-L/usr/lib#-L$SR/usr/lib#'
PC
chmod +x $W/bin/pkg-config; export PATH=$W/bin:$PATH
m() { n=$1; shift; rm -rf $B/$n; meson setup $B/$n $S/$n --cross-file $X --prefix=$P --libdir=lib --buildtype=release "$@" > $B/$n.setup.log 2>&1 || { tail -25 $B/$n.setup.log; exit 1; }
  ninja -C $B/$n > $B/$n.ninja.log 2>&1 || { grep -E 'error|FAILED' $B/$n.ninja.log | head -20; exit 1; }
  rm -rf ${DESTDIR:-/nonexistent-destdir}; DESTDIR=${DESTDIR:-} ninja -C $B/$n install > $B/$n.install.log 2>&1; echo "BUILT $n $(git -C $S/$n log -1 --format=%h)"; }
mkdir -p $B
# lane patches for intel-vaapi-driver (patches/va), applied in order to the pristine checkout:
# files the patches touch are restored (tracked) or removed (new in a patch) first
VA=$S/intel-vaapi-driver
for p in $W/lane/patches/va/*.patch; do
  for f in $(git -C $VA apply --numstat $p | cut -f3); do
    if git -C $VA ls-files --error-unmatch $f >/dev/null 2>&1; then git -C $VA checkout -- $f; else rm -f $VA/$f; fi
  done
done
for p in $W/lane/patches/va/*.patch; do git -C $VA apply $p; done
[ -e $P/lib/libva.so ] || m libva -Dwith_x11=no -Dwith_glx=no -Dwith_wayland=no -Ddriverdir=/opt/command-os/intel-gl/lib/va
# i965 dlopens the hybrid VP8/VP9 driver from its compiled-in driverdir: point it at the Mac kit
# (KITDIR), and install through DESTDIR so nothing is written to that path here.
KITDIR=${KITDIR:-~/claude-intel-gl/kit-va3}  # guest env: pass as run-m5.sh build-va.sh KITDIR=...
DESTDIR=$W/va-dest m intel-vaapi-driver -Dwith_x11=no -Dwith_wayland_drm=no -Denable_hybrid_codec=true -Dwith_gen4asm=no -Dgenerations=custom -Dcustom_generations=gen6,gen7,gen75 -Ddriverdir=$KITDIR/lib/va
m libva-utils -Dx11=false -Dwayland=false -Ddrm=true -Dtests=false
R=$W/va-stage/opt/command-os/intel-gl; rm -rf $W/va-stage; mkdir -p $R/lib/va $R/bin
cp -a $P/lib/libva*.so* $R/lib/; cp -a $W/va-dest$KITDIR/lib/va/*_drv_video.so $R/lib/va/; cp -a $P/bin/* $R/bin/
# hybrid codec (scripts/build-hybrid.sh): libcmrt + hybrid_drv_video.so, cmrt.conf
if [ -d $W/hybrid-stage ]; then cp -a $W/hybrid-stage/lib/libcmrt.so* $R/lib/; cp -a $W/hybrid-stage/lib/va/hybrid_drv_video.so $R/lib/va/
  mkdir -p $R/etc; cp -a $W/hybrid-stage/etc/cmrt.conf $R/etc/; fi
(cd $R && find . -type f | sort | xargs sha256sum) > $W/va.sums; wc -l < $W/va.sums; ls $R/bin | tr '\n' ' '

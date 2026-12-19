#!/bin/bash
# M5 guest: cross-build libva, libva-utils and intel-vaapi-driver (irql-notlessorequal fork, the one
# Arch ships as libva-intel-driver) for x86_64 into $P, then pack a kit at $W/va-stage.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; S=$W/src; P=$W/va-prefix; B=$W/va-build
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
  ninja -C $B/$n install > $B/$n.install.log 2>&1; echo "BUILT $n $(git -C $S/$n log -1 --format=%h)"; }
mkdir -p $B
[ -e $P/lib/libva.so ] || m libva -Dwith_x11=no -Dwith_glx=no -Dwith_wayland=no -Ddriverdir=/opt/command-os/intel-gl/lib/va
m intel-vaapi-driver -Dwith_x11=no -Dwith_wayland_drm=no -Denable_hybrid_codec=true -Dwith_gen4asm=no -Dgenerations=custom -Dcustom_generations=gen6,gen7,gen75 -Ddriverdir=$P/lib/dri
m libva-utils -Dx11=false -Dwayland=false -Ddrm=true -Dtests=false
R=$W/va-stage/opt/command-os/intel-gl; rm -rf $W/va-stage; mkdir -p $R/lib/va $R/bin
cp -a $P/lib/libva*.so* $R/lib/; cp -a $P/lib/dri/*_drv_video.so $R/lib/va/; cp -a $P/bin/* $R/bin/
(cd $R && find . -type f | sort | xargs sha256sum) > $W/va.sums; wc -l < $W/va.sums; ls $R/bin | tr '\n' ' '

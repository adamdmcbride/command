#!/bin/bash
# M5 guest: cross-build Crocus GL/GLES/EGL/GBM/GLX (glvnd) for x86_64 Haswell from this lane's Mesa
# copy (work/claude-intel-gl/mesa = 7fb148e3 + core27 + On-N, plus this lane's patches committed in
# its local git). Same options as Codex's mesa27 gl64 recipe, plus Intel tools.
#   B=build dir (default gl64)  STEP=setup|build|all   JOBS=6
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; M=$W/mesa; B=$W/${B:-gl64}; STEP=${STEP:-all}; JOBS=${JOBS:-6}
H=/var/tmp/intel74/mbp/hardware/hasvk; S=$H/m27/glsys64
export LD_LIBRARY_PATH=/var/tmp/command-mesa-toolchain/usr/lib/aarch64-linux-gnu:${LD_LIBRARY_PATH:-}
export PYTHONPATH=$H/host/usr/lib/python3/dist-packages:${PYTHONPATH:-}
export PATH=$H/host/usr/bin:$H/hsw27/tool27/src/compiler/clc:$H/hsw27/tool27/src/compiler/spirv:$PATH
X=$W/cross-gl64.ini
cat > $X <<INI
[binaries]
c = 'x86_64-linux-gnu-gcc'
cpp = 'x86_64-linux-gnu-g++'
ar = 'x86_64-linux-gnu-ar'
strip = 'x86_64-linux-gnu-strip'
pkg-config = 'pkg-config'
[properties]
needs_exe_wrapper = true
sys_root = '$S'
pkg_config_libdir = ['$S/usr/lib/x86_64-linux-gnu/pkgconfig','$S/usr/share/pkgconfig']
[host_machine]
system='linux'
cpu_family='x86_64'
cpu='x86_64'
endian='little'
[built-in options]
c_args=['-march=haswell','-mtune=haswell','-isystem','$S/usr/include/x86_64-linux-gnu','-isystem','$S/usr/include']
cpp_args=['-march=haswell','-mtune=haswell','-isystem','$S/usr/include/x86_64-linux-gnu','-isystem','$S/usr/include']
c_link_args=['-L$S/usr/lib/x86_64-linux-gnu','-Wl,-rpath-link,$S/usr/lib/x86_64-linux-gnu']
cpp_link_args=['-L$S/usr/lib/x86_64-linux-gnu','-Wl,-rpath-link,$S/usr/lib/x86_64-linux-gnu']
INI
echo "mesa $(git -C $M log --oneline -1)"; git -C $M status --short | head
if [ "$STEP" != build ] && [ ! -e $B/build.ninja ]; then
  meson setup $B $M --cross-file $X --buildtype=release -Doptimization=2 --wrap-mode=nofallback \
    -Dplatforms=wayland,x11 -Dgallium-drivers=crocus -Dvulkan-drivers=[] -Dglx=dri -Degl=enabled \
    -Dgbm=enabled -Dglvnd=enabled -Dgles1=enabled -Dgles2=enabled -Dllvm=disabled -Dmesa-clc=system \
    -Dintel-rt=disabled -Dbuild-tests=false -Dvideo-codecs=[] -Dcpp_std=c++17 -Dgallium-va=disabled \
    -Dtools=intel -Dlibdir=lib -Dprefix=/opt/command-os/intel-gl > $B.setup.log 2>&1 || { tail -30 $B.setup.log; exit 1; }
  grep -A40 -m1 'Configuration summary\|User defined options' $B.setup.log | tail -45 || :
fi
# GLES 1.1 on: it is a standard crocus can run, and EGL then marks configs EGL_OPENGL_ES_BIT, which the
# GL CTS surfaceless platform asks for when it makes a desktop GL 4.x context (its renderable-type switch
# only knows ES 2/3 and falls back to ES_BIT); without it every KHR-GL46 group stops at config selection.
[ ! -e $B/build.ninja ] || meson configure $B -Dgles1=enabled > /dev/null
if [ "$STEP" != setup ]; then
  rc=0; nice -n15 ninja -C $B -j$JOBS > $B.ninja.log 2>&1 || rc=$?
  echo "NINJA rc=$rc"; [ $rc = 0 ] || { grep -E 'FAILED|error' $B.ninja.log | head -20; exit 1; }
  rm -rf $B-stage; DESTDIR=$B-stage meson install -C $B --no-rebuild > $B.install.log 2>&1
  (cd $B-stage/opt/command-os/intel-gl && find . -type f -name '*.so*' | sort | xargs sha256sum) > $B.sums
  wc -l < $B.sums; grep -E 'crocus|EGL_mesa|gbm|GLX_mesa' $B.sums
fi

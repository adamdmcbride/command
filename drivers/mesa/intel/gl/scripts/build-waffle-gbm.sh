#!/bin/bash
# M5 guest: waffle 1.8.3 again, now with the GBM platform as well as surfaceless EGL, for piglit on the Mac
# (PIGLIT_PLATFORM=gbm). Reuses build-piglit.sh's cross-piglit.ini and piglit-pc; installs to waffle-prefix-gbm.
# piglit links libwaffle-1.so.0 dynamically, so the Mac only needs this lib dir ahead of the old one.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; WP=$W/waffle-prefix-gbm; H=/var/tmp/intel74/mbp/hardware/hasvk
export LD_LIBRARY_PATH=/var/tmp/command-mesa-toolchain/usr/lib/aarch64-linux-gnu:${LD_LIBRARY_PATH:-}
export PYTHONPATH=$W/pysite:$H/host/usr/lib/python3/dist-packages PATH=$H/host/usr/bin:$PATH
rm -rf $W/waffle-build-gbm $WP
meson setup $W/waffle-build-gbm $W/src/waffle --cross-file $W/cross-piglit.ini --buildtype=release -Dprefix=$WP -Dlibdir=lib \
  -Dglx=disabled -Dwayland=disabled -Dx11_egl=disabled -Dgbm=enabled -Dsurfaceless_egl=enabled \
  -Dbuild-manpages=false -Dbuild-htmldocs=false -Dbuild-examples=false -Dbuild-tests=false > $W/waffle-gbm.setup.log 2>&1 \
  || { tail -30 $W/waffle-gbm.setup.log; exit 1; }
grep -iE "gbm|surfaceless|backends" $W/waffle-gbm.setup.log | head -5
ninja -C $W/waffle-build-gbm install > $W/waffle-gbm.build.log 2>&1 || { grep -E "error|FAILED" $W/waffle-gbm.build.log | head; exit 1; }
ls $WP/lib; echo "WAFFLE_GBM done"

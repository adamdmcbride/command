#!/bin/bash
# glvar-build.sh VARIANT... (M5 guest): Crocus GL kits from the exact R-0687 bundle source, for CPU-overhead A/Bs.
#   o3      : -O3 -fno-semantic-interposition (bundle GL is -O2)
#   pgogen  : -O3 + -fprofile-generate -fprofile-update=atomic (training kit; GCOV_PREFIX at run time)
#   pgouse  : -O3 + profile-use through tools/pgo-cc, gcda from pgo-gl/data copied into b-pgo (same build dir as pgogen)
# Kits: pgo-gl/kit-gl-<variant>/gl/{lib,lib/dri,lib/gbm,share/glvnd/egl_vendor.d} (same layout as the bundle's kit/gl).
set -u
W=/mnt/command-os/work; ME=$W/claude-intel-perf; G=$ME/pgo-gl; mkdir -p $G; cd $G
BSRC=$ME/bundle/20261219b-r0687/src
H=/var/tmp/intel74/mbp/hardware/hasvk; C=$H/hsw27
export PYTHONPATH=$H/host/usr/lib/python3/dist-packages PATH=$H/host/usr/bin:$C/tool27/src/compiler/clc:$C/tool27/src/compiler/spirv:/usr/bin:/bin LD_LIBRARY_PATH=/var/tmp/command-mesa-toolchain/usr/lib/aarch64-linux-gnu
[ -d src ] || { cp -a $BSRC src && git -C src rev-parse --short HEAD > src.head; }
echo "src $(cat src.head)"; free -g | sed -n 2p
OPTS="--buildtype=release --wrap-mode=nofallback -Dplatforms=wayland,x11 -Dgallium-drivers=crocus -Dvulkan-drivers=[] -Dglx=dri -Degl=enabled -Dgbm=enabled -Dglvnd=enabled -Dgles1=enabled -Dgles2=enabled -Dllvm=disabled -Dmesa-clc=system -Dintel-rt=disabled -Dbuild-tests=false -Dvideo-codecs=[] -Dcpp_std=c++17 -Dgallium-va=disabled -Dtools=intel -Dlibdir=lib -Dprefix=/opt/command-os/intel-gl"
kit() { local b=$1 v=$2; rm -rf st-$v kit-gl-$v; DESTDIR=$G/st-$v meson install -C $b --no-rebuild > $v.install.log 2>&1 || return 1
  local L=st-$v/opt/command-os/intel-gl/lib K=kit-gl-$v/gl; mkdir -p $K/lib/dri $K/lib/gbm $K/share/glvnd/egl_vendor.d
  cp -a $L/libEGL_mesa.so* $L/libgallium-*.so $L/libgbm.so* $L/libGLX_mesa.so* $K/lib/; cp -a $L/dri/* $K/lib/dri/; cp -a $L/gbm/* $K/lib/gbm/ 2>/dev/null
  printf '{\n    "file_format_version" : "1.0.0",\n    "ICD" : {\n        "library_path" : "libEGL_mesa.so.0"\n    }\n}\n' > $K/share/glvnd/egl_vendor.d/50_mesa.json
  (cd kit-gl-$v && find . -type f | sort | xargs sha256sum > SHA256SUMS); rm -rf st-$v; echo "KIT kit-gl-$v $(du -sh kit-gl-$v | cut -f1)"; }
for v in "$@"; do
  case $v in
    o3) b=b-o3; X="-Dc_args=-fno-semantic-interposition -Dcpp_args=-fno-semantic-interposition" ;;
    pgogen) b=b-pgo; X="-Dc_args=-fno-semantic-interposition -Dcpp_args=-fno-semantic-interposition -Db_pgo=generate -Dc_link_args=-fprofile-update=atomic" ;;
    pgouse) b=b-pgo; X="" ;;
  esac
  if [ $v = pgouse ]; then
    [ -d data/src ] || { echo "NO_PROFILE_DATA"; exit 1; }
    cp -a data/src/. $b/src/   # gcda next to their objects (same absolute build dir as the training kit)
    # same build.ninja, profile-generate swapped for profile-use, compiles through pgo-cc (like Codex's use.ninja)
    sed -E -e "s#-fprofile-generate#-fprofile-use -fprofile-partial-training -Wno-missing-profile#g" \
        -e "s#^( command = )(x86_64-linux-gnu-g(cc|\+\+) )#\1$ME/pgo-cc \2#" $b/build.ninja > $b/use.ninja
    nice ninja -j${JOBS:-5} -C $b -f use.ninja > $v.build.log 2>&1 && kit $b $v && echo "BUILT $v" || { echo "BUILD_FAIL $v"; grep -m3 -E "error|FAILED" $v.build.log; }
    continue
  else
    # meson's c_args from the command line replace the cross file's: keep -march=haswell from it by appending
    CA="-march=haswell -mtune=haswell -isystem $H/m27/glsys64/usr/include/x86_64-linux-gnu -isystem $H/m27/glsys64/usr/include -fno-semantic-interposition"
    [ $v = pgogen ] && CA="$CA -fprofile-update=atomic"
    [ -d $b ] || meson setup $b src --cross-file=$ME/cross-gl64.ini -Doptimization=3 $OPTS -Dc_args="$CA" -Dcpp_args="$CA" \
      $( [ $v = pgogen ] && echo "-Db_pgo=generate" ) > $v.setup.log 2>&1 || { echo "SETUP_FAIL $v"; tail -5 $v.setup.log; continue; }
  fi
  nice ninja -j${JOBS:-5} -C $b > $v.build.log 2>&1 && kit $b $v && echo "BUILT $v" || { echo "BUILD_FAIL $v"; grep -m3 -E "error|FAILED" $v.build.log; }
done

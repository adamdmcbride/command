#!/bin/bash
# M5 Lima guest: build Crocus (GL/ES, -O2 like the installed native-v/CF Crocus) and HasVK (-O3 like native-v)
# from <src> into an install tree laid out like the Mac's native-cf: kit-<tag>/{lib64,lib64/dri,lib64/gbm,egl.json,hasvk.json}.
# usage: vm-build.sh <srcdir-name under claude-intel-perf> <tag> [gl|vk|all]
# One verdict line: BUILD_OK <tag> ... | BUILD_FAIL <why>
set -u
W=/mnt/command-os/work/claude-intel-perf; SRC=$W/$1; T=$2; WHAT=${3:-all}
C=/var/tmp/intel74/mbp/hardware/hasvk/hsw27; H=/var/tmp/intel74/mbp/hardware/hasvk/host/usr
export PYTHONPATH=$H/lib/python3/dist-packages PATH=$H/bin:$C/tool27/src/compiler/clc:$C/tool27/src/compiler/spirv:$PATH
export LD_LIBRARY_PATH=/var/tmp/command-mesa-toolchain/usr/lib/aarch64-linux-gnu
avail=$(awk '/MemAvailable/{print int($2/1048576)}' /proc/meminfo); [ "$avail" -ge 4 ] || { echo "BUILD_FAIL memory ${avail}G available"; exit 1; }
J=${JOBS:-6}; cd $W; K=$W/kit-$T; rm -rf $K; mkdir -p $K/lib64; B=${BDIR:-$T}  # BDIR: reuse one build dir across git branches (incremental)
COMMON=(-Dbuildtype=release -Dplatforms=wayland,x11 -Dllvm=disabled -Dmesa-clc=system -Dintel-rt=disabled -Dbuild-tests=false '-Dvideo-codecs=[]' -Dcpp_std=c++17 -Dwrap_mode=nofallback)
if [ $WHAT != vk ]; then
  [ -d gl-$B ] || meson setup gl-$B $SRC --cross-file $W/cross-gl64.ini -Doptimization=2 "${COMMON[@]}" -Dgallium-drivers=crocus '-Dvulkan-drivers=[]' \
     -Dglx=dri -Degl=enabled -Dgbm=enabled -Dglvnd=enabled -Dgles1=disabled -Dgles2=enabled -Dgallium-va=disabled -Dlibdir=lib -Dprefix=/opt/command-os/mesa27 \
     -Dtools=intel > gl-$B.setup.log 2>&1 || { echo "BUILD_FAIL gl setup $(tail -2 gl-$B.setup.log | tr '\n' ' ')"; exit 1; }
  nice ninja -j$J -C gl-$B > gl-$B.ninja.log 2>&1 || { echo "BUILD_FAIL gl $(grep -m2 -E 'error' gl-$B.ninja.log | tr '\n' ' ' | cut -c1-300)"; exit 1; }
  rm -rf stage-$B; DESTDIR=$W/stage-$B meson install -C gl-$B --no-rebuild > gl-$B.install.log 2>&1 || { echo "BUILD_FAIL gl install"; exit 1; }
  L=stage-$B/opt/command-os/mesa27/lib; cp -a $L/libEGL_mesa.so* $L/libgallium-*.so $L/libgbm.so* $L/libGLX_mesa.so* $K/lib64/
  mkdir -p $K/lib64/dri $K/lib64/gbm; cp -a $L/dri/crocus_dri.so $L/dri/libdril_dri.so $K/lib64/dri/ 2>/dev/null || cp -a $L/dri/* $K/lib64/dri/
  cp -a $L/gbm/* $K/lib64/gbm/ 2>/dev/null; cp -a gl-$B/src/intel/tools/intel_disasm $K/ 2>/dev/null
  printf '{\n    "file_format_version" : "1.0.0",\n    "ICD" : {\n        "library_path" : "libEGL_mesa.so.0"\n    }\n}\n' > $K/egl.json
fi
if [ $WHAT != gl ]; then
  [ -d vk-$B ] || meson setup vk-$B $SRC --cross-file $C/avx64.ini -Doptimization=3 "${COMMON[@]}" '-Dgallium-drivers=[]' -Dvulkan-drivers=intel_hasvk \
     -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dspirv-tools=disabled > vk-$B.setup.log 2>&1 || { echo "BUILD_FAIL vk setup $(tail -2 vk-$B.setup.log | tr '\n' ' ')"; exit 1; }
  nice ninja -j$J -C vk-$B src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so > vk-$B.ninja.log 2>&1 || { echo "BUILD_FAIL vk $(grep -m2 -E 'error' vk-$B.ninja.log | tr '\n' ' ' | cut -c1-300)"; exit 1; }
  cp vk-$B/src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so $K/lib64/libcommand_hasvk27.so
  printf '{"file_format_version":"1.0.1","ICD":{"library_path":"libcommand_hasvk27.so","api_version":"1.4.370"}}\n' > $K/hasvk.json
fi
(cd $K && find . -type f ! -name SHA256SUMS | sort | xargs sha256sum > SHA256SUMS)
echo "BUILD_OK $T $(cd $SRC && git rev-parse --short HEAD 2>/dev/null) $(du -sh $K | cut -f1)"

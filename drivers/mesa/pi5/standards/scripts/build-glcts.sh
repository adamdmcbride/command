#!/bin/bash
# M5 guest: builds Khronos VK-GL-CTS opengl-es-cts-3.2.14.1 (the GLES release Mesa CI pins in
# .gitlab-ci/container/build-deqp.sh) for the surfaceless EGL target: glcts + deqp-gles31.
# Used under the V3D no-device shim to see which tessellation/ES cases the driver refuses
# (route traces), not for pass/fail. Output: $R/glcts-build.
set -euo pipefail
W=/mnt/command-os/work; R=$W/claude-standards; TAG=opengl-es-cts-3.2.14.1
export R W TAG
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail
sh=$(mktemp -d /tmp/cstd-XXXX); mount -t tmpfs -o size=64m tmpfs $sh; mkdir $sh/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$R/cldeps/root/usr:$W/gl27-1216.6Rx9HcBx/sdk/usr:/usr,upperdir=$sh/up,workdir=$sh/work" $sh/usr
mount --bind $sh/usr /usr
export HOME=$R/home
C=$R/VK-GL-CTS
if [ ! -d $C/.git ]; then git init -q $C; git -C $C remote add origin https://github.com/KhronosGroup/VK-GL-CTS.git; fi
if ! git -C $C describe --tags --exact-match 2>/dev/null | grep -qx $TAG; then git -C $C fetch -q --depth 1 origin tag $TAG; git -C $C checkout -q $TAG; fi
git -C $C rev-parse HEAD
[ -f $C/.fetched ] || { (cd $C && python3 external/fetch_sources.py --insecure > $R/glcts-fetch.log 2>&1) && touch $C/.fetched; }
cmake -S $C -B $R/glcts-build -G Ninja -DDEQP_TARGET=surfaceless -DCMAKE_BUILD_TYPE=Release \
  -DSELECTED_BUILD_TARGETS="glcts;deqp-gles31" -DCMAKE_C_FLAGS=-w -DCMAKE_CXX_FLAGS=-w > $R/glcts-cmake.log 2>&1 || { tail -30 $R/glcts-cmake.log; exit 1; }
nice -n15 ninja -C $R/glcts-build -j${JOBS:-6} glcts deqp-gles31 > $R/glcts-ninja.log 2>&1 || { grep -E "FAILED|error" $R/glcts-ninja.log | head -20; exit 1; }
ls -la $R/glcts-build/external/openglcts/modules/glcts $R/glcts-build/modules/gles31/deqp-gles31
IN

#!/bin/bash
# M5 guest: cross-build Khronos VK-GL-CTS glcts (GL 4.6 KHR-GL46 + ES 3.2 KHR-GLES32 suites,
# Apache-2.0) for x86_64 surfaceless EGL.  Source: the Pi standards lane's checkout
# (work/claude-standards/VK-GL-CTS, opengl-cts-4.6.8.1, externals already fetched), read only;
# build dir and outputs are this lane's.  GLES/EGL link stubs = the Mac's own glvnd libEGL.so.1 /
# libGLESv2.so.2 / libGLdispatch.so.0 (copied to linklibs/), headers from this lane's Mesa include/.  Output: work/claude-intel-gl/glcts-bin.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; C=/mnt/command-os/work/claude-standards/VK-GL-CTS
B=$W/glcts64; O=$W/glcts-bin; SDK=$W/glsdk; JOBS=${JOBS:-6}
SYS=/var/tmp/intel74/mbp/hardware/hasvk/m27/glsys64
rm -rf $SDK; mkdir -p $SDK/include $SDK/lib/pkgconfig
cp -r $W/mesa/include/{EGL,KHR,GLES2,GLES3,GL} $SDK/include/
# zlib/libdrm headers copied in, so the sysroot's include dir (with an old spirv-tools/libspirv.h)
# never lands on the include path ahead of the CTS's own spirv-tools
cp $SYS/usr/include/{zlib.h,zconf.h} $SDK/include/; cp -r $SYS/usr/include/libdrm $SDK/include/ 2>/dev/null || :
cp -L $W/linklibs/libEGL.so.1 $W/linklibs/libGLESv2.so.2 $W/linklibs/libGLdispatch.so.0 $SDK/lib/
ln -sf libEGL.so.1 $SDK/lib/libEGL.so; ln -sf libGLESv2.so.2 $SDK/lib/libGLESv2.so
cat > $SDK/lib/pkgconfig/egl.pc <<PC
Name: egl
Description: link stub
Version: 1.5
Libs: -L$SDK/lib -lEGL
Cflags: -I$SDK/include
PC
T=$W/glcts-toolchain.cmake
cat > $T <<TC
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER x86_64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER x86_64-linux-gnu-g++)
set(CMAKE_FIND_ROOT_PATH $SDK $SYS)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
TC
export PKG_CONFIG_LIBDIR=$SDK/lib/pkgconfig PKG_CONFIG_PATH=
L="-L$SDK/lib -L$SYS/usr/lib/x86_64-linux-gnu -Wl,-rpath-link,$SYS/usr/lib/x86_64-linux-gnu -Wl,-rpath-link,$SDK/lib"
[ "${FRESH:-0}" = 1 ] && rm -rf $B; [ -e $B/build.ninja ] || cmake -G Ninja -S $C -B $B -DCMAKE_TOOLCHAIN_FILE=$T -DDEQP_TARGET=surfaceless -DCMAKE_BUILD_TYPE=Release \
  -DZLIB_INCLUDE_DIR=$SDK/include -DSELECTED_BUILD_TARGETS="glcts" -DCMAKE_C_FLAGS="-w -march=haswell" -DCMAKE_CXX_FLAGS="-w -march=haswell" \
  -DCMAKE_EXE_LINKER_FLAGS="$L" -DCMAKE_SHARED_LINKER_FLAGS="$L" > $B.setup.log 2>&1 || { tail -30 $B.setup.log; exit 1; }
nice -n15 ninja -C $B -j$JOBS glcts > $B.build.log 2>&1 || { grep -E "FAILED|error" $B.build.log | head -20; exit 1; }
rm -rf $O; mkdir -p $O; cp $B/external/openglcts/modules/glcts $O/
# test data and case lists the binary reads at run time
cp -r $B/external/openglcts/modules/gl_cts $O/ 2>/dev/null || :
for d in $B/external/openglcts/modules/*/; do [ -d "$d" ] && cp -r "$d" $O/ 2>/dev/null || :; done
du -sh $O; ls $O | head

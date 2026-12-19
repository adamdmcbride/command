#!/bin/bash
# M5 guest: cross-build waffle 1.8.3 (surfaceless EGL only) and piglit (GL, GLES2/3 tests; waffle
# dispatch) for x86_64, to run headless on the Mac with PIGLIT_PLATFORM=surfaceless_egl.
# Sources: work/claude-intel-gl/src/{waffle,piglit} (gitlab.freedesktop.org/mesa, shallow clones);
# build-time Python modules mako/markupsafe/numpy from PyPI wheels unpacked to work/claude-intel-gl/pysite.
# Link stubs: the Mac's own glvnd libOpenGL/libGL/libGLX/libEGL/libGLESv2/libGLdispatch in linklibs/.
# Output: work/claude-intel-gl/piglit-bin (bin/, tests/, shader test files) ready to tar to the Mac.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; S=/var/tmp/intel74/mbp/hardware/hasvk/m27/glsys64; JOBS=${JOBS:-6}
PC=$W/piglit-pc; WP=$W/waffle-prefix; O=$W/piglit-bin
T=$W  # piglit (cmake) builds on the host mount; waffle (meson) is installed once. The guest root disk is shared and full.
H=/var/tmp/intel74/mbp/hardware/hasvk
# meson/ninja from the hasvk host tools (as build-gl.sh); build-time Python modules from pysite
export LD_LIBRARY_PATH=/var/tmp/command-mesa-toolchain/usr/lib/aarch64-linux-gnu:${LD_LIBRARY_PATH:-}
export PYTHONPATH=$W/pysite:$H/host/usr/lib/python3/dist-packages PATH=$H/host/usr/bin:$PATH
rm -rf $PC; mkdir -p $PC $W/piglit-inc
# waffle's surfaceless platform includes gbm.h and links libgbm: header from our Mesa build, stub from linklibs
cp $W/gl64-series-stage/opt/command-os/intel-gl/include/gbm.h $W/glsdk/include/
[ -e $W/linklibs/libgbm.so ] || cp -L $W/gl64-series-stage/opt/command-os/intel-gl/lib/libgbm.so.1 $W/linklibs/libgbm.so
printf 'Name: gbm\nDescription: gbm\nVersion: 27.0.0\nLibs: -L%s/linklibs -lgbm\nCflags: -I%s/glsdk/include\n' $W $W > $PC/gbm.pc
# private pkg-config dir: only what we want piglit/waffle to see (no X11/xcb/wayland/udev)
cp $S/usr/lib/x86_64-linux-gnu/pkgconfig/libdrm.pc $PC/
sed -i "s#^prefix=.*#prefix=$S/usr#" $PC/libdrm.pc
for l in egl:EGL glesv2:GLESv2 opengl:OpenGL gl:GL; do n=${l%%:*}; lib=${l##*:}
  printf 'Name: %s\nDescription: glvnd %s\nVersion: 1.7.0\nLibs: -L%s/linklibs -l%s\nCflags: -I%s/glsdk/include\n' $n $n $W $lib $W > $PC/$n.pc; done
cp $W/cross-gl64.ini $W/cross-piglit.ini
sed -i "s#^pkg_config_libdir = .*#pkg_config_libdir = ['$PC']#" $W/cross-piglit.ini
# meson prefixes pkg-config -I paths with sys_root, so name the GL/EGL headers and link stubs directly
sed -i "s#^c_args=\['#c_args=['-I$W/glsdk/include','#; s#^c_link_args=\['#c_link_args=['-L$W/linklibs','-Wl,-rpath-link,$W/linklibs','#" $W/cross-piglit.ini
# waffle
if [ ! -e $WP/lib/libwaffle-1.so.0 ]; then
  rm -rf $T/waffle-build
  meson setup $T/waffle-build $W/src/waffle --cross-file $W/cross-piglit.ini --buildtype=release -Dprefix=$WP -Dlibdir=lib \
    -Dglx=disabled -Dwayland=disabled -Dx11_egl=disabled -Dgbm=disabled -Dsurfaceless_egl=enabled \
    -Dbuild-manpages=false -Dbuild-htmldocs=false -Dbuild-examples=false -Dbuild-tests=false > $W/waffle.setup.log 2>&1 || { tail -30 $W/waffle.setup.log; exit 1; }
  ninja -C $T/waffle-build install > $W/waffle.build.log 2>&1 || { grep -E "error|FAILED" $W/waffle.build.log | head; exit 1; }
fi
ls $WP/lib $WP/lib/pkgconfig
sed -i "s#^prefix=.*#prefix=$WP#" $WP/lib/pkgconfig/waffle-1.pc; cp $WP/lib/pkgconfig/waffle-1.pc $PC/
# piglit
cat > $W/piglit-toolchain.cmake <<TC
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER x86_64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER x86_64-linux-gnu-g++)
set(CMAKE_SYSROOT $S)
set(CMAKE_FIND_ROOT_PATH $W/glsdk $WP $S)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_C_FLAGS "-march=haswell -I$W/glsdk/include -isystem $S/usr/include/x86_64-linux-gnu -isystem $S/usr/include")
set(CMAKE_CXX_FLAGS "-march=haswell -I$W/glsdk/include -isystem $S/usr/include/x86_64-linux-gnu -isystem $S/usr/include")
set(CMAKE_EXE_LINKER_FLAGS "-L$W/linklibs -Wl,-rpath-link,$W/linklibs -L$S/usr/lib/x86_64-linux-gnu -Wl,-rpath-link,$S/usr/lib/x86_64-linux-gnu -Wl,--push-state,--no-as-needed -lstdc++ -lm -Wl,--pop-state")
set(CMAKE_SHARED_LINKER_FLAGS "-L$W/linklibs -Wl,-rpath-link,$W/linklibs -L$S/usr/lib/x86_64-linux-gnu -Wl,-rpath-link,$S/usr/lib/x86_64-linux-gnu -Wl,--push-state,--no-as-needed -lstdc++ -lm -Wl,--pop-state")
TC
export PKG_CONFIG_LIBDIR=$PC PKG_CONFIG_PATH= PKG_CONFIG_SYSROOT_DIR=
B=$T/piglit-build
if [ ! -e $B/build.ninja ]; then
  cmake -G Ninja -S $W/src/piglit -B $B -DCMAKE_TOOLCHAIN_FILE=$W/piglit-toolchain.cmake -DCMAKE_BUILD_TYPE=Release \
    -DPython3_EXECUTABLE=/usr/bin/python3 -DPIGLIT_USE_WAFFLE=ON -DPIGLIT_BUILD_GL_TESTS=ON -DPIGLIT_BUILD_GLES1_TESTS=OFF \
    -DPIGLIT_BUILD_GLES2_TESTS=ON -DPIGLIT_BUILD_GLES3_TESTS=ON -DPIGLIT_BUILD_CL_TESTS=OFF -DPIGLIT_BUILD_GLX_TESTS=OFF \
    -DPIGLIT_BUILD_WGL_TESTS=OFF -DPIGLIT_BUILD_DMA_BUF_TESTS=OFF -DPIGLIT_BUILD_VK_TESTS=OFF -DPIGLIT_SSE2=ON \
    -DOpenGL_GL_PREFERENCE=GLVND -DOPENGL_opengl_LIBRARY=$W/linklibs/libOpenGL.so.0 -DOPENGL_gl_LIBRARY=$W/linklibs/libGL.so.1 \
    -DOPENGL_glx_LIBRARY=$W/linklibs/libGLX.so.0 -DOPENGL_INCLUDE_DIR=$W/glsdk/include -DOPENGL_egl_LIBRARY=$W/linklibs/libEGL.so.1 \
    -DOPENGL_EGL_INCLUDE_DIR=$W/glsdk/include -DCMAKE_DISABLE_FIND_PACKAGE_X11=ON -DPIGLIT_USE_WAYLAND=OFF -DPIGLIT_USE_GBM=ON -DPIGLIT_USE_X11=OFF > $W/piglit.setup.log 2>&1 || { tail -40 $W/piglit.setup.log; exit 1; }
fi
grep -iE "waffle|x11|egl|libdrm" $W/piglit.setup.log | head
nice -n15 ninja -C $B -j$JOBS -k 50 > $W/piglit.build.log 2>&1 || { echo "NINJA failed"; grep -E "FAILED|error:" $W/piglit.build.log | head -30; }
echo "built $(find $B/bin -type f -perm -u+x | wc -l) test programs"

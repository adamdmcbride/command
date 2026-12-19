#!/bin/bash
# Build a surfaceless glcts (VK-GL-CTS, Khronos, Apache-2.0) in the M5 Lima guest, so KHR-GL4x
# compile, link, API and state cases can run under the no-device shim between Pi runs.
# Pixel results under the shim mean nothing; only compile/link/API/InternalError outcomes do.
#   (host) builder/guest bash /mnt/command-os/work/claude-gl46/cts-build.sh
set -euo pipefail
D=/mnt/command-os/work/claude-gl46/cts
mkdir -p "$D"; cd "$D"
avail=$(free -g | awk '/^Mem:/{print $7}'); [ "$avail" -ge 5 ] || { echo "only ${avail} GB available"; exit 3; }
test -d src || git clone -q --depth 1 https://github.com/KhronosGroup/VK-GL-CTS src
git -C src log -1 --format='CTS %H %cs' | tee version.txt
(cd src && python3 external/fetch_sources.py --skip-vulkan-sc 2>&1 || python3 external/fetch_sources.py) | tail -3
# glvnd's eglGetDisplay(EGL_DEFAULT_DISPLAY) does not choose the surfaceless platform
# (EGL_BAD_PARAMETER), so the surfaceless target asks for it by name.
f=src/framework/platform/surfaceless/tcuSurfacelessPlatform.cpp
grep -q '0x31DD /* EGL_PLATFORM_SURFACELESS_MESA */, EGL_DEFAULT_DISPLAY' "$f" ||
  sed -i 's|m_eglDisplay = m_egl.getDisplay(NULL);|m_eglDisplay = m_egl.getPlatformDisplay(0x31DD /* EGL_PLATFORM_SURFACELESS_MESA */, EGL_DEFAULT_DISPLAY, NULL);|' "$f"
grep -q '0x31DD' "$f" || { echo "surfaceless display edit did not apply"; exit 6; }
# The surfaceless target asks desktop GL contexts for an EGL_OPENGL_ES_BIT config; ask for
# EGL_OPENGL_BIT when the profile is not ES.
grep -q 'gl46: desktop GL config' "$f" ||
  sed -i 's|^\(\s*\)default:\n||; /frame_buffer_attribs.push_back(EGL_OPENGL_ES_BIT);/c\        frame_buffer_attribs.push_back(contextType.getProfile() == glu::PROFILE_ES ? EGL_OPENGL_ES_BIT : EGL_OPENGL_BIT); // gl46: desktop GL config' "$f"
grep -q 'gl46: desktop GL config' "$f" || { echo "surfaceless config edit did not apply"; exit 6; }
# GL/EGL/GLES headers and glvnd libraries: Codex's parent build deps (read only).
d=/mnt/command-os/work/gl27-1216.6Rx9HcBx/deps/usr; l=$d/lib/aarch64-linux-gnu
mkdir -p build; cd build
test -f build.ninja || PKG_CONFIG_PATH=$l/pkgconfig PKG_CONFIG_SYSROOT_DIR= cmake -G Ninja ../src \
  -DDEQP_TARGET=surfaceless -DCMAKE_BUILD_TYPE=Release -DSELECTED_BUILD_TARGETS=glcts \
  -DGLES2_LIBRARIES=$l/libGLESv2.so -DGLES3_LIBRARIES=$l/libGLESv2.so \
  -DGLES2_INCLUDE_PATH=$d/include -DGLES3_INCLUDE_PATH=$d/include \
  -DCMAKE_C_FLAGS=-I$d/include -DCMAKE_CXX_FLAGS=-I$d/include \
  -DCMAKE_EXE_LINKER_FLAGS="-L$l -Wl,-rpath-link,$l" >cmake.log 2>&1 || { tail -20 cmake.log; exit 4; }
nice -n19 ninja -j3 glcts >ninja.log 2>&1 || { grep -m10 -E 'error|FAILED' ninja.log; exit 5; }
ls -la external/openglcts/modules/glcts && echo CTS_BUILD_OK

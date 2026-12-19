#!/bin/bash
# Pi (native, nice 15): Eigen, OpenXR-SDK-Source loader, Monado runtime, OpenXR-CTS.
# Installs into ~/claude-khronos/inst. Logs in ~/claude-khronos/logs/oxr-*.log.
# ONLY=<eigen|openxr-sdk|monado|cts> runs just that step.
set -euo pipefail
K=$HOME/claude-khronos; S=$K/src; B=$K/build; I=$K/inst; L=$K/logs; J=${JOBS:-3}; ONLY=${ONLY:-}
export PYTHONPATH=$S/jinja/src${PYTHONPATH:+:$PYTHONPATH}   # Jinja2 3.1.6 from source (Pi has markupsafe only)
want() { [ -z "$ONLY" ] || [ "$ONLY" = "$1" ]; }
fail() { grep -m10 -E "FAILED|error|CMake Error" "$1"; exit 1; }
if want eigen; then echo "== eigen"
  cmake -S $S/eigen -B $B/eigen -G Ninja -DCMAKE_INSTALL_PREFIX=$I -DBUILD_TESTING=OFF -DEIGEN_BUILD_DOC=OFF > $L/oxr-eigen.log 2>&1 && ninja -C $B/eigen install >> $L/oxr-eigen.log 2>&1 || fail $L/oxr-eigen.log
fi
if want openxr-sdk; then echo "== openxr-sdk"
  cmake -S $S/OpenXR-SDK-Source -B $B/openxr-sdk -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I -DBUILD_TESTS=ON \
    -DBUILD_WITH_XLIB_HEADERS=OFF -DBUILD_WITH_XCB_HEADERS=OFF -DBUILD_WITH_WAYLAND_HEADERS=ON -DPRESENTATION_BACKEND=wayland > $L/oxr-sdk.log 2>&1 || fail $L/oxr-sdk.log
  nice -n15 ninja -C $B/openxr-sdk -j$J install >> $L/oxr-sdk.log 2>&1 || fail $L/oxr-sdk.log
fi
if want monado; then echo "== monado"
  # Temporary integration-only switch (openxr/monado-no-realtime.patch, off by default): KHR_MONADO_NO_REALTIME_PRIORITY=1
  # skips the REALTIME queue request until V3DV returns VK_ERROR_NOT_PERMITTED for it. Drop it then.
  git -C $S/monado apply --check $K/openxr/monado-no-realtime.patch 2>/dev/null && git -C $S/monado apply $K/openxr/monado-no-realtime.patch
  cmake -S $S/monado -B $B/monado -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_INSTALL_PREFIX=$I -DCMAKE_PREFIX_PATH=$I \
    -DXRT_HAVE_XLIB=OFF -DXRT_HAVE_XCB=OFF -DXRT_HAVE_OPENGL_GLX=OFF -DXRT_FEATURE_SERVICE=ON -DXRT_FEATURE_WINDOW_PEEK=OFF \
    -DXRT_BUILD_DRIVER_SIMULATED=ON -DXRT_BUILD_DRIVER_QWERTY=OFF -DXRT_HAVE_SYSTEMD=OFF -DBUILD_TESTING=ON > $L/oxr-monado.log 2>&1 || fail $L/oxr-monado.log
  nice -n15 ninja -C $B/monado -j$J install >> $L/oxr-monado.log 2>&1 || fail $L/oxr-monado.log
fi
if want cts; then echo "== cts"
  # The CTS only builds with the xlib presentation backend (its wayland/xcb backends switch the CTS off).
  cmake -S $S/OpenXR-CTS -B $B/openxr-cts -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I -DCMAKE_PREFIX_PATH=$I \
    -DBUILD_WITH_XLIB_HEADERS=ON -DBUILD_WITH_XCB_HEADERS=OFF -DBUILD_WITH_WAYLAND_HEADERS=OFF -DPRESENTATION_BACKEND=xlib -DBUILD_CONFORMANCE_TESTS=ON > $L/oxr-cts.log 2>&1 || fail $L/oxr-cts.log
  nice -n15 ninja -C $B/openxr-cts -j$J >> $L/oxr-cts.log 2>&1 || fail $L/oxr-cts.log
fi
echo VERDICT build-openxr ok

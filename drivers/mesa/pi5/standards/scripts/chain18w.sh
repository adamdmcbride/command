#!/bin/bash
# Pi (caller holds the GPU lock): the kwin half of chain18 (kit-f17): eglcs on a window surface with the Wayland
# protocol trace, and dEQP-EGL wide_color/hdr_metadata on Wayland. Queue it with chain18w-queue.sh, which takes the
# lock only once plasmashell runs and /run/command-kde/kde02 exists; this script checks again inside the lock.
P=$HOME/claude-standards; cd $P; VK=$P/kit-va7; W=/run/command-kde/kde02
VA="LIBVA_DRIVERS_PATH=$VK/dri LIBVA_DRIVER_NAME=v4l2_request"
withkit() {
  local k=$P/$1; shift; local t; t=$(mktemp -d /tmp/cstd-c18-XXXX)
  timeout ${BOXT:-120} env HOME=$t MESA_SHADER_CACHE_DISABLE=true $VA LD_LIBRARY_PATH=$VK:$k \
    __EGL_VENDOR_LIBRARY_FILENAMES=$k/egl.json ${XENV:-} "$@" 2>&1 | grep -v "^libva\|^\[hevc\|^FIT BT"; rm -rf $t
}
if ! { [ -S $W ] && pgrep -x plasmashell > /dev/null; }; then echo "DESKTOP DOWN: skipped"; echo CHAIN18W_DONE; exit 0; fi
rs() { dmesg 2>/dev/null | grep -c "v3d.*Resetting GPU"; }
R0=$(rs)
chk() { local n; n=$(rs); if [ "$n" != "$R0" ]; then echo "V3D RESET during: $1 (reset lines $R0 -> $n); stopping"; dmesg | grep "v3d.*Resetting GPU" | tail -3; echo "CHAIN18W_DONE"; exit 3; fi; }
echo "=== eglcs wayland kit-f17"
BOXT=90 XENV="WAYLAND_DISPLAY=$W WAYLAND_DEBUG=client" withkit kit-f17 $P/bin/eglcs wayland > runs/n1219/eglcs-wl2.log 2>&1
grep -v "^\[" runs/n1219/eglcs-wl2.log | tail -13
echo "--- compositor: supported features/primaries/tfs, descriptions, ready/failed"
grep -o "wp_color_manager_v1@[0-9]*\.supported_[a-z_]*([0-9]*)" runs/n1219/eglcs-wl2.log | sed "s/@[0-9]*//" | sort | uniq -c
echo "set_image_description $(grep -c 'set_image_description' runs/n1219/eglcs-wl2.log)"
grep -o "wp_image_description_v1@[0-9]*\.\(ready\|ready2\|failed\)([^)]*)" runs/n1219/eglcs-wl2.log | sed "s/@[0-9]*//;s/(.*//" | sort | uniq -c
gzip -f runs/n1219/eglcs-wl2.log
G='\.(wide_color|hdr_metadata)\.'
chk "previous step" CHAIN18W_DONE
echo "=== dEQP-EGL wayland kit-f17"; TAG=cs ONLY="$G" WL=$W KIT=kit-f17 BUDGET=200 ./egl-run.sh | tail -5
chk "last step" CHAIN18W_DONE
echo CHAIN18W_DONE

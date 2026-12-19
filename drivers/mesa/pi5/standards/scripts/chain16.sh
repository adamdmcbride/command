#!/bin/bash
# Pi (caller holds the GPU lock): EGL colorspaces + HDR metadata (eglcs.patch, kit-f13). probes/eglcs.cpp on surfaceless
# (system driver and kit-f13) and on the running kwin with WAYLAND_DEBUG=client, so the log shows whether each image
# description reached the compositor (ready) or was refused (failed); then dEQP-EGL wide_color/hdr_metadata on both
# platforms (surfaceless: claude-perf build; Wayland: this lane's build).
P=$HOME/claude-standards; cd $P; W=/run/command-kde/kde02
echo "=== eglcs surfaceless system"; timeout 60 env HOME=$P/home $P/bin/eglcs surfaceless 2>&1 | tail -14
echo "=== eglcs surfaceless kit-f13"; BOXT=60 ./one-probe.sh kit-f13 eglcs surfaceless 2>&1 | tail -14
echo "=== eglcs wayland kit-f13"
BOXT=90 PENV="WAYLAND_DISPLAY=$W WAYLAND_DEBUG=client" ./one-probe.sh kit-f13 eglcs wayland > runs/n1219/eglcs-wl.log 2>&1
grep -v "^\[" runs/n1219/eglcs-wl.log | tail -14
echo "--- protocol: managers, descriptions sent, ready/failed"
grep -o "wp_color_manager_v1@[0-9]*\.supported_[a-z_]*([0-9]*)" runs/n1219/eglcs-wl.log | sort | uniq -c | head -30
grep -c "set_image_description" runs/n1219/eglcs-wl.log
grep -o "wp_image_description_creator_params_v1@[0-9]*\.[a-z_]*([^)]*)" runs/n1219/eglcs-wl.log | sed "s/@[0-9]*//" | sort | uniq -c
grep -o "wp_image_description_v1@[0-9]*\.\(ready\|ready2\|failed\)([^)]*)" runs/n1219/eglcs-wl.log | sed "s/@[0-9]*//" | sort | uniq -c
grep -o "wp_color_manager_v1@[0-9]*\.create_windows_scrgb" runs/n1219/eglcs-wl.log | wc -l
gzip -f runs/n1219/eglcs-wl.log
G='\.(wide_color|hdr_metadata)\.'
for k in kit-f13 system; do echo "=== dEQP-EGL surfaceless $k"; TAG=cs ONLY="$G" KIT=$k BUDGET=240 ./egl-run.sh | tail -6; done
echo "=== dEQP-EGL wayland kit-f13"; TAG=cs ONLY="$G" WL=$W KIT=kit-f13 BUDGET=240 ./egl-run.sh | tail -6
echo CHAIN16_DONE

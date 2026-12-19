#!/bin/bash
# Runs <cmd> inside a private headless Weston (GL renderer on the GPU through the current driver env), with
# its own XDG_RUNTIME_DIR and socket; nothing touches the desktop session. Weston is stopped by its recorded
# PID at the end. Usage: with-weston.sh <cmd...>   (WESTON=<prefix> to override; WSIZE=1280x720)
# Pi: our own build (scripts/build-weston.sh). MacBook: the official Arch weston package, extracted privately
# (WESTON=~/claude-khronos/inst/weston-pkg/usr); WESTON_MODULE_MAP points it at its relocated modules.
K=$HOME/claude-khronos; W=${WESTON:-$K/inst/weston}
R=$(mktemp -d /tmp/claude-khronos-xdg.XXXXXX); chmod 700 $R
export XDG_RUNTIME_DIR=$R; unset DISPLAY WAYLAND_DISPLAY
S=${WSIZE:-1280x720}
LW=$(ls -d $W/lib/libweston-* 2>/dev/null | grep -v '\.so' | head -1)
export WESTON_MODULE_MAP="headless-backend.so=$LW/headless-backend.so;gl-renderer.so=$LW/gl-renderer.so;kiosk-shell.so=$W/lib/weston/kiosk-shell.so"
LD_LIBRARY_PATH=$W/lib:$W/lib/weston:${LD_LIBRARY_PATH:-} $W/bin/weston --backend=headless --renderer=gl \
  --shell=kiosk --socket=khr-0 --width=${S%x*} --height=${S#*x} --idle-time=0 > $R/weston.log 2>&1 &
WP=$!
for i in $(seq 100); do [ -S $R/khr-0 ] && break; kill -0 $WP 2>/dev/null || break; sleep 0.1; done
if [ ! -S $R/khr-0 ]; then echo "WESTON failed"; cat $R/weston.log; kill $WP 2>/dev/null; rm -rf $R; exit 3; fi
grep -iE "renderer|EGL|GL version|GL renderer|dmabuf" $R/weston.log | head -8 | sed 's/^/WESTON: /'
export WAYLAND_DISPLAY=khr-0
"$@"; rc=$?
kill $WP 2>/dev/null; wait $WP 2>/dev/null; rm -rf $R; exit $rc

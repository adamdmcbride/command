#!/bin/bash
# Pi, inside one locked GPU run: starts a private monado-service (simulated HMD + controllers, main
# compositor rendering into its offscreen debug image on V3DV), runs one OpenXR client, stops the service.
# Usage: xr-run.sh <logname> <client cmd...>   (always a private XDG_RUNTIME_DIR)
set -u
K=$HOME/claude-khronos; I=$K/inst; L=$K/logs/openxr; mkdir -p $L
# Monado is itself a server: always its own private runtime dir (its IPC socket goes there); it reaches the
# desktop only through an absolute WAYLAND_DISPLAY from scripts/with-screen.sh.
export XDG_RUNTIME_DIR=$K/run; mkdir -p -m 700 $K/run
case ${WAYLAND_DISPLAY:-} in ""|/*) ;; *) echo "xr-run: WAYLAND_DISPLAY must be an absolute path"; exit 4;; esac
export XR_RUNTIME_JSON=$I/share/openxr/1/openxr_monado.json LD_LIBRARY_PATH=$I/lib:${LD_LIBRARY_PATH:-}
# R-0684: with a live session (scripts/with-screen.sh) Monado shows its compositor in a Wayland window.
if [ -n "${WAYLAND_DISPLAY:-}" ]; then export XRT_COMPOSITOR_FORCE_WAYLAND=1; else export XRT_COMPOSITOR_FORCE_DEBUG_IMAGE=1; fi
export SIMULATED_ENABLE=1 ${XR_EXTRA_ENV:-}
N=$1; shift
# monado-service polls stdin with epoll, which refuses /dev/null: give it a pipe that stays open.
exec 7< <(sleep 100000); SLP=$!
$I/bin/monado-service <&7 > $L/$N.service.log 2>&1 & SVC=$!
for i in $(seq 50); do [ -S $XDG_RUNTIME_DIR/monado_comp_ipc ] && break; kill -0 $SVC 2>/dev/null || break; sleep 0.2; done
# hello_xr quits on the first stdin byte or EOF ("Press any key to shutdown"): its stdin is a pipe that
# closes after XR_CLIENT_SECS (default 60), which is the run length.
"$@" < <(sleep ${XR_CLIENT_SECS:-60}) > $L/$N.client.log 2>&1; RC=$?
kill $SVC 2>/dev/null; wait $SVC 2>/dev/null; kill $SLP 2>/dev/null
echo "XRRUN $N rc=$RC"; exit $RC

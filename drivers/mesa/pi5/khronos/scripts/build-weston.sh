#!/bin/bash
# Pi / MacBook native: private Weston (upstream gitlab.freedesktop.org/wayland/weston, MIT) with only the
# headless backend + GL renderer, as a private nested compositor for runs that need a window (Firefox WebGL:
# its gfx probe only tests X11/Wayland, so --headless gets no WebGL). Prefix: ~/claude-khronos/inst/weston.
set -euo pipefail
K=$HOME/claude-khronos; S=$K/src/weston; B=$K/build/weston; I=$K/inst/weston; TAG=${WESTON_TAG:-14.0.2}
[ -d $S ] || git clone -q --depth 1 -b $TAG https://gitlab.freedesktop.org/wayland/weston.git $S
git -C $S log -1 --format='weston %h %cs'
[ -d $B ] || nice -n 15 meson setup $B $S --prefix=$I -Dbackend-drm=false -Dbackend-headless=true -Dbackend-wayland=false \
  -Dbackend-x11=false -Dbackend-rdp=false -Dbackend-vnc=false -Dbackend-pipewire=false -Dbackend-default=headless \
  -Drenderer-gl=true -Dxwayland=false -Dsystemd=false -Dremoting=false -Dpipewire=false -Dshell-ivi=false \
  -Dshell-kiosk=true -Dcolor-management-lcms=false -Dimage-jpeg=false -Dimage-webp=false \
  -Ddemo-clients=false -Dsimple-clients=egl -Dtools= -Dtests=false -Ddoc=false 2>&1 | tail -n 15
nice -n 15 ninja -C $B install | tail -n 2
ls $I/bin; echo VERDICT build-weston ok

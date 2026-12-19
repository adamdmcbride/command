#!/bin/bash
# Pi: build a private prefix ~/claude-perf/pfx-NAME = prefix-next with every Mesa library swapped for KIT's.
#   mkpfx.sh NAME KITDIR
set -eu; n=$1; k=$(cd "$2" && pwd); d=$HOME/claude-perf/pfx-$n; rm -rf "$d"; mkdir -p "$d"
cp -a /opt/command-os/mesa-command/. "$d/"; L=$d/lib
for f in libgallium-27.0.0-devel.so libvulkan_broadcom.so libEGL_mesa.so.0.0.0 libgbm.so.1.0.0 libGLX_mesa.so.0.0.0; do rm -f "$L/$f"; cp "$k/$f" "$L/$f"; done
rm -f "$L/dri/libdril_dri.so"; cp "$k/libdril_dri.so" "$L/dri/libdril_dri.so"
rm -f "$L/gbm/dri_gbm.so"; cp "$k/dri_gbm.so" "$L/gbm/dri_gbm.so"
cd "$L"; sha256sum libgallium-27.0.0-devel.so libEGL_mesa.so.0.0.0 libGLX_mesa.so.0.0.0 dri/libdril_dri.so gbm/dri_gbm.so libgbm.so.1.0.0 | cut -c1-16 | tr '\n' ' '; echo " pfx-$n"

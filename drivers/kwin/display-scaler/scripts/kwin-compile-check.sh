#!/bin/bash
# Compile-check (g++ -fsyntax-only) the KWin files changed by patches 0001-0004 against the Pi's own
# Qt6/KF6/epoxy/libdrm/GL headers, with generated config and protocol headers in stub/.
cd /mnt/command-os/work/claude-upscale-display/kwin-p030 || exit 1
I=$PWD/../pi-inc
mkdir -p stub
printf '#pragma once\n#define KWIN_EXPORT\n' > stub/kwin_export.h
sed -e 's/\${PROJECT_VERSION_PATCH}/2/; s/\${[A-Z_]*}//g; s/#cmakedefine01 \([A-Z0-9_]*\)/#define \1 0/' src/config-kwin.h.cmake > stub/config-kwin.h
sed -i 's/#define HAVE_GBM_BO_GET_FD_FOR_PLANE 0/#define HAVE_GBM_BO_GET_FD_FOR_PLANE 1/' stub/config-kwin.h
if [ -f ../gen.tgz ]; then mkdir -p stub/wayland && tar xzf ../gen.tgz -C stub && rm ../gen.tgz
  # this KWin expects qtwaylandscanner's destroy_global hook, which the Pi's Qt does not generate
  for h in stub/qwayland-server-*.h; do sed -i -E 's/^( *)virtual void ([a-z0-9_]+)_destroy_resource\(Resource \*resource\);/&\n\1virtual void \2_destroy_global() {}/' $h; done
  cp stub/qwayland-server-*.h stub/wayland-*-server-protocol.h stub/wayland/; fi
KF=""; for d in $I/KF6/*; do [ -d $d ] && KF="$KF -I$d"; done
QT=""; for d in $I/qt6/*; do [ -d $d ] && QT="$QT -I$d"; done
F="-std=c++23 -fPIC -fsyntax-only -Istub -Isrc -I$I -I$I/qt6 $QT $KF -I$I/libdrm -I$I/pipewire-0.3 -I$I/spa-0.2 -I$I/libei-1.0"
for f in "$@"; do
  b=$(basename $f .cpp); : > stub/moc_$b.cpp
  out=$(g++ $F $f 2>&1 | grep -E "error|fatal" | head -4)
  if [ -z "$out" ]; then echo "OK $f"; else echo "FAIL $f"; echo "$out"; fi
done

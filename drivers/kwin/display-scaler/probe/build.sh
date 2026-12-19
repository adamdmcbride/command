#!/bin/bash
# Build the probe for one target inside the Command OS build VM.
# build.sh aarch64|x86_64 SYSROOT OUT   (SYSROOT has include/, lib/, share/wayland-protocols)
set -euo pipefail
arch=$1 root=$2 out=$3; here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$out"; P=$root/share/wayland-protocols/stable
wayland-scanner client-header $P/xdg-shell/xdg-shell.xml $out/xdg-shell-client-protocol.h
wayland-scanner private-code  $P/xdg-shell/xdg-shell.xml $out/xdg-shell-protocol.c
wayland-scanner client-header $P/viewporter/viewporter.xml $out/viewporter-client-protocol.h
wayland-scanner private-code  $P/viewporter/viewporter.xml $out/viewporter-protocol.c
wayland-scanner client-header $P/presentation-time/presentation-time.xml $out/presentation-time-client-protocol.h
wayland-scanner private-code  $P/presentation-time/presentation-time.xml $out/presentation-time-protocol.c
cc=gcc; cxx=g++; [ $arch = x86_64 ] && cc=x86_64-linux-gnu-gcc cxx=x86_64-linux-gnu-g++
I="-I$out -I$root/include"
$cc -O2 -c $I $out/xdg-shell-protocol.c -o $out/xdg.o
$cc -O2 -c $I $out/viewporter-protocol.c -o $out/vp.o
$cc -O2 -c $I $out/presentation-time-protocol.c -o $out/pt.o
# Link against the target's own loader and libwayland (copied into SYSROOT/lib).
$cxx -O2 -std=c++20 $I $here/scanout_probe.cpp $out/xdg.o $out/vp.o $out/pt.o -o $out/scanout-probe \
  $root/lib/libvulkan.so.1 $root/lib/libwayland-client.so.0 -Wl,--allow-shlib-undefined -static-libstdc++ -static-libgcc
for s in full.vert world.frag upscale.frag hud.vert hud.frag; do glslangValidator -V -I$here $here/$s -o $out/$s.spv >/dev/null; done
echo BUILD_OK $arch

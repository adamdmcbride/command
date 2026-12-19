#!/bin/bash
# Runs in the M5 guest. Downloads the sources and tools h264gpu needs from
# official upstream sources into $G/dl and records sha256 in $G/dl/SHA256SUMS.
# Nothing is installed: Debian packages are unpacked with dpkg-deb -x.
#   fetch-tools.sh G
set -euo pipefail
G=${1:?usage: fetch-tools.sh WORKDIR}
mkdir -p "$G/dl" "$G/tools"
cd "$G/dl"
get() { [ -s "$2" ] || curl -fsSL --retry 3 -o "$2.part" "$1" && { [ -s "$2" ] || mv "$2.part" "$2"; }; }
get https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz ffmpeg-7.1.6.tar.xz
get https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz.asc ffmpeg-7.1.6.tar.xz.asc
[ -d x264/.git ] || git clone -q https://code.videolan.org/videolan/x264.git x264
git -C x264 checkout -q stable
# Debian trixie glslang/SPIRV-Tools (deb.debian.org via apt-get download)
for p in glslang-tools spirv-tools; do ls ${p}_*.deb >/dev/null 2>&1 || apt-get download -q $p; done
for d in *.deb; do dpkg-deb -x "$d" "$G/tools/root"; done
sha256sum *.tar.xz *.asc *.deb > SHA256SUMS
echo "x264 $(git -C x264 rev-parse HEAD)" >> SHA256SUMS
cat SHA256SUMS

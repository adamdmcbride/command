#!/bin/bash
# bld.sh NAME: Pi arm64 binary from this checkout (same flags as pi-1/bld-vk.sh) -> pi-out/NAME/godot ; one verdict line
set -u
B=$HOME/Developer/command-build; P=$B/pi-1; G=$(cd $(dirname $0) && pwd); N=$1; O=$G/pi-out; mkdir -p $O/$N
export PATH=$P/w:$B/venv/bin:/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin
cd $G || exit 1
bash $B/build-lock.sh take pi-lean >/dev/null
nice -n 10 scons platform=linuxbsd target=template_release production=no optimize=speed disable_path_overrides=no arch=arm64 use_llvm=yes use_static_cpp=no wayland=no accesskit=no debug_symbols=no lto=none CC=clang CXX=clang++ AR=ar RANLIB=ranlib import_env_vars=PATH,HOME -j14 > $O/$N.log 2>&1; r=$?
bash $B/build-lock.sh release pi-lean >/dev/null
f=$(ls -t bin/godot.linuxbsd.template_release.arm64* | head -1)
[ $r = 0 ] && cp "$f" $O/$N/godot && echo "BLD_PASS $N $(git rev-parse --short HEAD) $(ls -l $O/$N/godot | awk "{print \$5}")" || { echo "BLD_FAIL $N rc=$r"; grep -m4 error $O/$N.log | cut -c1-200; }

#!/bin/bash
# M5 guest: clone the open-source Haswell VA-API stack (source only) into work/claude-intel-gl/src.
set -u
S=/mnt/command-os/work/claude-intel-gl/src; mkdir -p $S; cd $S
c() { [ -d $2 ] || git clone -q $1 $2 || { echo "CLONE_FAIL $1"; return; }; echo "$2 $(git -C $2 describe --tags --always 2>/dev/null) $(git -C $2 log -1 --format='%h %cs')"; }
c https://github.com/intel/libva libva
c https://github.com/intel/libva-utils libva-utils
c https://github.com/irql-notlessorequal/intel-vaapi-driver intel-vaapi-driver
c https://github.com/intel/intel-vaapi-driver intel-vaapi-driver-intel
c https://github.com/intel/intel-hybrid-driver intel-hybrid-driver
c https://github.com/intel/cmrt cmrt

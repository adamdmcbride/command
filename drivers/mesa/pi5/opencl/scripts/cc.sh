#!/bin/bash
# M5 guest: compiles a host-side probe (C/C++) against the OpenCL ICD loader in the deps sysroot.
#   cc.sh src.c|src.cpp out [extra flags]
set -euo pipefail
W=/mnt/command-os/work; D=$W/claude-standards/cldeps
src=$1; out=$2; shift 2
case $src in *.cpp) c=g++; std=-std=c++17;; *) c=gcc; std=-std=gnu11;; esac
$c $std -O2 -Wall -I$D/root/usr/include -DCL_TARGET_OPENCL_VERSION=300 "$src" -o "$out" -L$D/root/usr/lib/aarch64-linux-gnu -Wl,-rpath-link,$D/root/usr/lib/aarch64-linux-gnu -l:libOpenCL.so.1 -lm -lpthread "$@"

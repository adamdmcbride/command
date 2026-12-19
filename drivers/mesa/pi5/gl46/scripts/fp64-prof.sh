#!/bin/bash
# Profile one fp64 builtin compile (probe fp64time) under the no-device shim, in the Lima
# guest, against a finished build:  fp64-prof.sh RUN CASE [LIMIT_S] [MEM_MB]
# Samples flush every second, so a run stopped by the memory cap still reports.
# Results: $R/RUN/prof-CASE.{raw,out,txt}; the report's head lines on stdout.
set -u
test -n "${IN_SDK:-}" || exec env IN_SDK=1 "$(dirname "$0")/in-sdk.sh" "$0" "$@"
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-gl46 run=${1:?run} case=${2:?case} limit=${3:-600} mem=${4:-4000}
kit=$R/$run/kit log=$R/$run
h=$(mktemp -d "/tmp/profhome.XXXXXX"); trap 'rm -rf "$h"' EXIT
mkdir "$h/loader"; ln -s "$orig/work/libexpat.so.1.11.2" "$h/loader/libexpat.so.1"
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > "$h/vendor.json"
gcc -O1 -shared -fPIC -pthread "$R/sigprof.c" -o "$h/sigprof.so" || exit 2
dl=$orig/deps/usr/lib/aarch64-linux-gnu
( ulimit -v $((mem * 1024)); ulimit -c 0
  HOME=$h MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$h/vendor.json \
  LD_PRELOAD=$h/sigprof.so:$orig/work/libv3d_noop_drm_shim.so LD_LIBRARY_PATH=$h/loader:$kit:$dl \
  SIGPROF_OUT=$log/prof-$case.raw SIGPROF_FLUSH=1 FP64ONLY=$case PROBE_NOGPU=1 V3D_DEBUG=shaderdb \
  timeout "$limit" nice -n10 "$kit/probe" fp64time ) > "$log/prof-$case.out" 2>&1
echo "rc=$?" >> "$log/prof-$case.out"
python3 "$R/sigprof-report.py" "$log/prof-$case.raw" 40 > "$log/prof-$case.txt" 2>&1
echo "PROF $run $case: $(grep -h '^TIME\|^rc=' "$log/prof-$case.out" | tr '\n' ' ') $(grep -h '^SAMPLES\|^RSS' "$log/prof-$case.txt" | tr '\n' ' ')"

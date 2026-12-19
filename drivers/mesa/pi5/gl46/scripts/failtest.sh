#!/bin/bash
# 0059 check: a failed V3D compile must not crash, must stay out of the disk cache, and its
# draws/dispatches must be skipped with one error per stage. Needs a kit built with
# SERIES=series-failtest (series + test-only 9003, which fails the stages named in
# V3D_TEST_FAIL_COMPILE).   failtest.sh RUN     (Lima guest; runs under in-sdk.sh)
# The disk cache is ON (private XDG_CACHE_HOME) and every case runs twice, so the second run
# also reads whatever the first stored. One line per case; exit 1 if any case crashed.
set -u
test -n "${IN_SDK:-}" || exec env IN_SDK=1 "$(dirname "$0")/in-sdk.sh" "$0" "$@"
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-gl46 run=${1:?run}
kit=$R/$run/kit log=$R/$run/failtest; mkdir -p "$log"
h=$(mktemp -d "/tmp/failhome.XXXXXX"); trap 'rm -rf "$h"' EXIT
mkdir "$h/loader"; ln -s "$orig/work/libexpat.so.1.11.2" "$h/loader/libexpat.so.1"
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > "$h/vendor.json"
dl=$orig/deps/usr/lib/aarch64-linux-gnu
bad=0
[ -x "$kit/probe" ] || { echo "FAILTEST FAIL: no $kit/probe (build without NOTESTS)"; exit 1; }
one() { # name fail-stages [prog] probe-args...   (prog: probe by default)
  local name=$1 fail=$2; shift 2
  local prog=probe; case "${1:-}" in shaderops) prog=shaderops; shift;; esac
  # A fresh disk cache per case: pass 1 starts empty; pass 2 reads what pass 1 stored, so a
  # forced failure seen again in pass 2 shows the failed compile was not cached.
  local cache=$h/cache-$name; mkdir -p "$cache"
  local ver=(MESA_GL_VERSION_OVERRIDE=4.5 MESA_GLSL_VERSION_OVERRIDE=450)
  [ $prog = shaderops ] && ver=()  # shaderops asks for a 4.6 core context itself
  for pass in 1 2; do
    ( ulimit -v $((6000 * 1024)); ulimit -c 0
      env HOME=$h XDG_CACHE_HOME=$cache __EGL_VENDOR_LIBRARY_FILENAMES=$h/vendor.json \
      LD_PRELOAD=$orig/work/libv3d_noop_drm_shim.so LD_LIBRARY_PATH=$h/loader:$kit:$dl \
      V3D_TEST_FAIL_COMPILE=$fail PROBE_NOGPU=1 "${ver[@]}" FP64ONLY=determinant_dmat4 \
      timeout 300 "$kit/$prog" "$@" ) > "$log/$name.$pass.out" 2> "$log/$name.$pass.err"
    local rc=$?
    local forced skipped
    forced=$(grep -c 'V3D_TEST_FAIL_COMPILE: failing' "$log/$name.$pass.err")
    skipped=$(grep -c 'shader failed to compile' "$log/$name.$pass.err")
    echo "CASE $name pass $pass fail=${fail:-none} rc=$rc forced=$forced skipped_msgs=$skipped $(tail -1 "$log/$name.$pass.out" | cut -c1-80)"
    # Any crash or exec failure fails; a forced stage must be reported as failed.
    [ $rc -ge 126 ] && bad=1
    [ -n "$fail" ] && [ "$forced" = 0 ] && bad=1
  done
}
one none ""
one fragment fragment
one vertex vertex
one compute compute shaderops csderiv
one all all
one fp64-vertex vertex fp64time
echo "CACHE entries per case: $(for c in "$h"/cache-*; do printf "%s=%s " "${c##*cache-}" "$(find "$c" -type f | wc -l)"; done)"
echo "FAILTEST $([ $bad = 0 ] && echo PASS || echo FAIL) (no crash in any case)"
exit $bad

#!/bin/bash
# Run the surfaceless glcts (cts-build.sh) on a case list under the no-device shim, in the
# Lima guest, against a build's kept libraries:  cts-shim.sh RUN LIST [LIMIT_S]
#   RUN  = a finished KIT=1 build directory in $R (its kit/ holds the libraries)
#   LIST = a file in $R/cts-lists
# Only compile, link, API and state outcomes mean anything here (the shim draws nothing).
# Results: $R/RUN/cts/LIST.{qpa,out,results}; one summary line on stdout.
set -u
test -n "${IN_SDK:-}" || exec env IN_SDK=1 "$(dirname "$0")/in-sdk.sh" "$0" "$@"
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-gl46 run=${1:?run} list=${2:?list} limit=${3:-1500}
out=$R/$run/kit log=$R/$run/cts; mkdir -p "$log"
h=$(mktemp -d "/tmp/ctshome.XXXXXX"); trap 'rm -rf "$h"' EXIT
mkdir "$h/loader"; ln -s "$orig/work/libexpat.so.1.11.2" "$h/loader/libexpat.so.1"
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$out/libEGL_mesa.so.0\"}}" > "$h/vendor.json"
dl=$orig/deps/usr/lib/aarch64-linux-gnu
cd "$R/cts/build/external/openglcts/modules"
env ${CTS_ENV:-} EGL_PLATFORM=surfaceless HOME=$h XDG_CACHE_HOME=$h MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$h/vendor.json \
LD_PRELOAD=$orig/work/libv3d_noop_drm_shim.so LD_LIBRARY_PATH=$h/loader:$out:$dl \
 timeout -k 10 "$limit" nice -n10 ./glcts --deqp-caselist-file="$R/cts-lists/$list" \
  --deqp-log-filename="$log/$list.qpa" --deqp-surface-type=pbuffer --deqp-gl-config-name=rgba8888d24s8ms0 \
  --deqp-log-images=disable --deqp-log-shader-sources=disable \
  --deqp-surface-width=64 --deqp-surface-height=64 --deqp-watchdog=disable \
  > "$log/$list.out" 2> "$log/$list.err"
echo "rc=$?" >> "$log/$list.out"
python3 - "$log/$list.qpa" > "$log/$list.results" <<'PY'
import re, sys
name = None
for line in open(sys.argv[1], errors="replace"):
    m = re.match(r'#beginTestCaseResult (\S+)', line)
    if m: name = m.group(1); continue
    m = re.search(r'<Result StatusCode="([^"]+)"', line)
    if m and name: print(name, m.group(1)); name = None
    if line.startswith('#terminateTestCaseResult') and name: print(name, 'Crash:' + line.split()[-1]); name = None
PY
echo "CTS $run $list: $(awk '{print $2}' "$log/$list.results" | sort | uniq -c | tr -s ' \n' ' ') of $(wc -l < "$R/cts-lists/$list") listed; $(tail -1 "$log/$list.out")"

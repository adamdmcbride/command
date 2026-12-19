#!/bin/bash
# conf.sh [BUNDLE_DIR] — R-0687 step 2 on the MacBook: every conformance suite against the bundled kit, unattended
# and resumable (rerun = continue). Default BUNDLE_DIR: ~/command-hardware-test/bundle/current.
# Order: GL/GLES/EGL official mustpass (glcts, 256x256 surfaces) -> OpenCL CTS (full csv) -> Vulkan video
# (mustpass video + VK lane ffmpeg clips) -> Khronos lane suites (OpenVX on crocus, WebGL 2.0.1) -> piglit all (gbm) -> the rest of
# the official Vulkan mustpass (1.4.7.1, 3.2M cases: days, so last). Every GPU part goes through gpu.sh
# (run.lock + cooling request, yield to waiters, 95/98 C, <= 1150 s per hold, >= 3 GB free).
# One summary: BUNDLE_DIR/CONFORMANCE.txt, followed on the screen by a konsole (R-0684). SYCL: not on this machine.
set -u
R=$(cd "$(dirname "$0")" && pwd); B=$(readlink -f "${1:-$HOME/command-hardware-test/bundle/current}"); K=$B/kit
O=$B/conf; mkdir -p "$O/state"; S=$B/CONFORMANCE.txt; P=$O/progress.log; touch "$S" "$P"
say() { echo "$(date -u +%FT%TZ) $*" >> "$P"; }
sum() { echo "$*" >> "$S"; say "$*"; }
done_() { [ -f "$O/state/$1" ]; }; mark() { touch "$O/state/$1"; }
. "$R/desk-env.sh"
view() { [ -n "${VP:-}" ] && kill -0 "$VP" 2>/dev/null && return
  ( desk_env >/dev/null 2>&1 && QT_QPA_PLATFORM=wayland setsid konsole --separate --hide-menubar -p tabtitle="R-0687 conformance (MacBook)" \
      -e tail -n 60 -F "$S" "$P" >/dev/null 2>&1 < /dev/null & echo $! > "$O/viewer.pid" ); VP=$(cat "$O/viewer.pid" 2>/dev/null); }
cool70() { local z t; for z in /sys/class/thermal/thermal_zone*; do [ "$(cat $z/type 2>/dev/null)" = x86_pkg_temp ] && break; done
  for t in $(seq 1 120); do [ "$(cat $z/temp 2>/dev/null || echo 0)" -le 70000 ] && return 0; sleep 30; done; }
hold() { # hold NAME TIMEOUT cmd... : repeat gpu.sh holds until the command exits 0; stop the whole run on disk/heat
  local n=$1 to=$2 rc heat=0; shift 2
  for h in $(seq 1 ${MAXHOLDS:-400}); do view
    bash "$R/gpu.sh" "$to" "$O/$n.gpu.log" "$@"; rc=$?
    case $rc in 0) return 0 ;; 70) sum "STOP disk under 3 GB at $n"; exit 70 ;; 98) heat=$((heat+1)); if [ $heat -ge 3 ]; then sum "STOP heat abort (98 C) 3 times at $n"; exit 98; fi
        sum "HEAT abort (98 C) at $n ($heat of 3): cooling to 70 C, then the same part resumes"; cool70 ;;
      75) sleep 120 ;; *) sleep 20 ;; esac
  done; return 1; }
grep -q '^START' "$S" || sum "START R-0687 conformance kit=$K $(cat "$K/series.txt" 2>/dev/null | wc -l) patches; $(cat "$B/base.txt" 2>/dev/null)"
view
DRV_GL=(LD_LIBRARY_PATH=$K/gl/lib LIBGL_DRIVERS_PATH=$K/gl/lib/dri GBM_BACKENDS_PATH=$K/gl/lib/gbm __EGL_VENDOR_LIBRARY_FILENAMES=$K/gl/share/glvnd/egl_vendor.d/50_mesa.json __GLX_VENDOR_LIBRARY_NAME=mesa)

# 1. GL / GLES / EGL: official mustpass configurations
if ! done_ gl; then
  python3 -I "$R/gl-jobs.py" "$HOME/claude-intel-gl/glcts/gl_cts/data/mustpass" > "$O/gl-jobs.tsv"
  mkdir -p "$O/gl"
  while IFS=$'\t' read -r n lst args note; do
    done_ "gl-$n" && continue
    hold "gl-$n" 1150 bash "$R/conf-glcts.sh" "$K/gl" "$O/gl" "$n" "$lst" $args >/dev/null
    python3 -I "$R/qpa-rest.py" "$lst" "$O/gl/$n.rest" "$O/gl/$n.sum" "$O"/gl/$n.*.qpa >/dev/null
    sum "GL $n: $(grep '^CTS' "$O/gl/$n.sum" | tr '\n' ' ') bad=$(grep -c '^BAD' "$O/gl/$n.sum") ${note#\#}"
    zstd -q --rm -f "$O"/gl/$n.*.qpa 2>/dev/null; mark "gl-$n"
  done < "$O/gl-jobs.tsv"; mark gl; fi

# 3. OpenCL CTS (rusticl on crocus): every line of the official full csv, one binary per hold
if ! done_ opencl; then
  CB=$HOME/claude-intel-gl/cts-bin; mkdir -p "$O/opencl"
  grep -v '^#' "$CB/opencl_conformance_tests_full.csv" | grep . | while IFS=, read -r name cmd; do
    id=$(echo "$name" | tr -c 'A-Za-z0-9' _); done_ "cl-$id" && continue
    bin=$(basename "${cmd%% *}"); args=${cmd#"${cmd%% *}"}
    hold "cl-$id" 1150 env LD_LIBRARY_PATH=$K/cl/lib RUSTICL_ENABLE=crocus RUSTICL_FEATURES=fp64 OCL_ICD_VENDORS=$K/cl/etc/OpenCL/vendors \
      HOME=$O/home bash -c "cd $CB && ./$bin $args > $O/opencl/$id.log 2>&1; echo RC \$? >> $O/opencl/$id.log; exit 0"
    sum "OPENCL $name: $(grep -E -m1 'PASSED [0-9]+ of|FAILED [0-9]+ of|passed|FAILED' "$O/opencl/$id.log" | cut -c1-120) $(tail -1 "$O/opencl/$id.log")"
    mark "cl-$id"; done; mark opencl; fi

# Vulkan lists: the official 1.4.7.1 mustpass, chunked; run with the VK lane's resumable runner (cts-parts.sh
# under its gpurun.sh), VDIR given relative to ~/claude-intel-vk as that runner expects
VK=$O/vk; mkdir -p "$VK/lists"
if [ ! -f "$VK/lists/.ok" ]; then
  zstd -dc "$HOME/command-hardware-test/bundle/mustpass/vk-mustpass-1.4.7.1.tar.zst" | tar -C "$VK" -xf -
  for f in $(cat "$VK/vk-default.txt"); do g=$(echo "${f#vk-default/}" | sed 's#\.txt$##; s#/#-#g')
    grep '^dEQP-VK' "$VK/$f" | split -l 20000 -d -a 3 - "$VK/lists/$g-"; done
  rm -rf "$VK/vk-default"; touch "$VK/lists/.ok"; fi
VDIR=$(python3 -c "import os,sys;print(os.path.relpath(sys.argv[1], os.path.expanduser('~/claude-intel-vk')))" "$K/vk")
vkrun() { local f=$1 n=vk-$1
  done_ "$n" && return 0
  [ "$(df -k --output=avail / | tail -1)" -ge $((3*1024*1024)) ] || { sum "STOP disk under 3 GB at $n"; exit 70; }
  view
  (cd ~/claude-intel-vk && HASVK_RT_PIPELINE=1 bash bin/cts-parts.sh "$VDIR" "$n" "$VK/lists/$f" 60 > "$VK/parts-$n.txt" 2>&1
   bash bin/cts-sum.sh "$VDIR" "$n" > "$VK/$n.sum" 2>&1)
  sum "VK $f: $(grep '^CTS' "$VK/$n.sum" | tr '\n' ' ') bad=$(grep -c '^BAD' "$VK/$n.sum") crash=$(grep -c '^CRASH' "$VK/$n.sum") $(tail -1 "$VK/parts-$n.txt")"
  zstd -q --rm -f "$K/vk"/cts-$n.*.qpa 2>/dev/null
  tail -1 "$VK/parts-$n.txt" | grep -q 'PARTS_STOP' && { sum "STOP Vulkan runner stopped at $n (heat or lock)"; exit 98; }
  mark "$n"; }

# 4. Vulkan video: mustpass video groups, then the VK lane's ffmpeg Vulkan Video clip checks
if ! done_ video; then
  for f in $(ls "$VK/lists" | grep '^video-'); do vkrun "$f"; done
  (cd ~/claude-intel-vk && bash bin/gpurun.sh 14000 900 "$K/vk/vid.log" bash vidclips/vidtest.sh "$VDIR") >/dev/null 2>&1
  sum "VIDEO ffmpeg clips: $(grep -c 'frames_match' "$K/vk/vid.log" 2>/dev/null) clips; $(grep -o 'VIDTEST [^ ]* rc=[0-9]* frames_match=[0-9/]*' "$K/vk/vid.log" 2>/dev/null | awk '{split($4,a,"=");split(a[2],b,"/"); if (b[1]==b[2]&&b[2]>0) p++; else f++} END {printf "match=%d mismatch=%d", p, f}')"
  mark video; fi

# 5. Khronos lane suites (OpenVX on crocus, WebGL 2.0.1): suite.sh takes no lock and uses the driver env given
if ! done_ khronos; then
  for p in $(~/claude-khronos/suite.sh list); do done_ "khr-$p" && continue
    hold "khr-$p" 1150 env "${DRV_GL[@]}" LD_LIBRARY_PATH=$K/gl/lib:$K/cl/lib VK_DRIVER_FILES=$K/vk/icd.json VK_ICD_FILENAMES=$K/vk/icd.json \
      CL_KIT_DIR=$K/cl bash -c '~/claude-khronos/suite.sh run "$0"; rc=$?; [ $rc = 4 ] && exit 0; exit $rc' "$p"
    mark "khr-$p"; done
  sum "KHRONOS: $(~/claude-khronos/suite.sh status 2>&1 | tail -3 | tr '\n' ' ')"; mark khronos; fi

# 5b. piglit (profile all) on PIGLIT_PLATFORM=gbm with the GL lane's waffle-gbm, after the other GL/CL/Khronos
#     suites and before the multi-day Vulkan rest (which stays last); glinfo smoke check first, harness skip if it fails
if ! done_ piglit; then
  PR=$O/piglit
  hold piglit 1150 bash "$R/piglit-step.sh" "$K/gl" "$PR" "$O"
  if [ -f "$O/piglit.harness" ]; then sum "PIGLIT skipped: harness problem, not a driver result: $(cat "$O/piglit.harness")"
  else bash "$R/piglit-step.sh" "$K/gl" "$PR" "$O" summary > "$O/piglit-summary.txt" 2>&1 || true
    sum "PIGLIT all (gbm): $(tail -12 "$O/piglit-summary.txt" | tr -s ' \n' ' ')"; fi
  mark piglit; fi

# 6. the rest of the Vulkan mustpass
for f in $(ls "$VK/lists" | grep -v '^video-' | grep -v '^\.'); do vkrun "$f"; done
sum "SYCL: not installed on this machine (nothing to run)"
sum "DONE R-0687 conformance $(date -u +%FT%TZ)"

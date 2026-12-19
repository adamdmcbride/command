#!/bin/bash
# Khronos lane: the full conformance suites as resumable parts, for the R-0687 unattended run on one bundled
# driver per machine. The caller (the Pi or Iris perf lane's run script) holds the GPU lock, the fan/heat
# rules and the driver environment; this script never takes a lock and never overrides the driver unless
# CL_KIT_DIR / KHR_PRIVATE_DRIVER say so.
#
#   suite.sh list            one part id per line, cheapest first; every part ends in under 19 minutes
#   suite.sh run <part>      runs one part; skipped if already done (resumable). Exit 0 = done (pass or fail
#                            recorded), 3 = suspected V3D reset (Pi guard; leave this part out), 4 = refused
#                            (no desktop session / missing build)
#   suite.sh status          counts of done / suspected / todo parts
#
# Results: ~/claude-khronos/logs/final/<part>.txt (output), <part>.done (rc + summary line). Desktop rule
# R-0684/R-0685: windows (Firefox, Monado, glTF) and terminals go on the live KDE/Hyprland screen.
set -u
K=$HOME/claude-khronos; F=$K/logs/final; mkdir -p $F
if grep -qa "Raspberry Pi" /proc/device-tree/model 2>/dev/null; then M=pi; E=$K/env; else M=mac; E=$K; fi
export SCREEN=$E/with-screen.sh
T_MAX=1080   # 18 min per part, inside the 19-20 min locked-run limit

# ---- OpenCL (SYCL, OpenVX): the bundled driver's rusticl unless CL_KIT_DIR names a lane kit -------------
cl_env() {
  if [ $M = pi ]; then
    if [ -n "${CL_KIT_DIR:-}" ]; then . $K/sycl/cl-env.sh; else export RUSTICL_ENABLE=v3d; fi
    export ACPP_VISIBILITY_MASK=ocl LD_LIBRARY_PATH=$K/inst/acpp/lib:$K/inst/compat:${LD_LIBRARY_PATH:-}
  else
    if [ -n "${CL_KIT_DIR:-}" ]; then MAC_CLKIT=$CL_KIT_DIR . $K/mac-cl-env.sh; else export RUSTICL_ENABLE=crocus RUSTICL_FEATURES=fp64; fi
  fi
}

# ---- part lists -------------------------------------------------------------------------------------------
webgl_parts() {  # WebGL 2.0.1 CTS (includes the WebGL 1 pages it lists), 30 pages per part at most
  python3 -I $K/webgl/parts.py $K/src/WebGL/sdk/tests 2.0.1 30 > $F/webgl-parts.txt
  awk '{print "webgl-2.0.1-" $1}' $F/webgl-parts.txt
}
sycl_parts() { ls $K/build/sycl-cts/bin 2>/dev/null | grep '^test_' | sed 's/^/sycl-/'; }
openvx_slices() { grep -oE '^ "[a-z0-9-]+ ' ${OVX_RUNNER:-$K/openvx/run-cts.sh} | tr -d ' "'; }
openvx_parts() { openvx_slices | sed 's/^/openvx-/'; }
openxr_parts() {  # OpenXR CTS (conformance_cli) on Monado's simulated HMD, Vulkan2 and Vulkan, 25 tests a part
  local cli=$K/build/openxr-cts/src/conformance/conformance_cli/conformance_cli
  [ -x $cli ] || return 0
  (cd $(dirname $cli) && ./conformance_cli --list-tests 2>/dev/null) | sed -n 's/^  \([^ ].*\)$/\1/p' > $F/openxr-tests.txt
  split -d -a 2 -l 25 $F/openxr-tests.txt $F/openxr-chunk.
  for g in vulkan2 vulkan; do for c in $F/openxr-chunk.*; do echo "openxr-$g-${c##*.}"; done; done
}
ktx_parts() {  # every valid KTX2 file of the KTX-Software CTS goldens + resources, uploaded through Vulkan
  local S=$K/src/KTX-Software/tests
  [ -x $K/ktx/ktxvk ] || return 0
  { find $S/cts/clitests/golden -name '*.ktx2'; find $S/resources -name '*.ktx' -o -name '*.ktx2' |
    while read f; do head -c 8 "$f" | grep -q "^version" || echo "$f"; done; } | sort > $F/ktx-files.txt
  split -d -a 2 -l 250 $F/ktx-files.txt $F/ktx-chunk.
  for c in $F/ktx-chunk.*; do echo "ktx-${c##*.}"; done
}
gltf_parts() {  # every glTF-Sample-Assets model variant, Vulkan and OpenGL backends, 40 models a part
  [ -x $K/gltf/gltfrender ] || return 0
  split -d -a 2 -l 40 $K/gltf/models.txt $F/gltf-chunk.
  for be in vulkan opengl; do for c in $F/gltf-chunk.*; do echo "gltf-$be-${c##*.}"; done; done
}
anari_parts() { [ -x $K/build/anari/anariCts ] && printf 'anari-visgl\nanari-helide_gpu\n'; return 0; }

list() {
  if [ $M = pi ]; then ktx_parts; gltf_parts; openxr_parts; anari_parts; openvx_parts; sycl_parts; webgl_parts
  else OVX_RUNNER=$K/openvx/run-cts.sh openvx_parts; webgl_parts; fi
}

# ---- run one part -----------------------------------------------------------------------------------------
guarded() {  # Pi: V3D reset / plasmashell / STOP guard around the command; Mac: plain
  if [ $M = pi ]; then GUARD_NO_STOP=1 $E/guard.sh final-$P "$@"; else "$@"; fi
}
run() {
  P=$1; O=$F/$P.txt
  [ -e $F/$P.done ] && { echo "SKIP $P (done: $(cat $F/$P.done))"; return 0; }
  [ -e $K/logs/SUSPECT-final-$P ] && { echo "SKIP $P (suspected V3D reset)"; return 3; }
  local rc sum
  case $P in
    webgl-2.0.1-*)
      local name=${P#webgl-2.0.1-} line n inc
      [ -s $F/webgl-parts.txt ] || webgl_parts > /dev/null
      line=$(awk -v p="$name" '$1==p' $F/webgl-parts.txt); [ -n "$line" ] || { echo "no part $name"; return 4; }
      n=$(echo "$line" | awk '{print $2}'); inc=$(echo "$line" | cut -d' ' -f3-)
      local T=$(( 60 + n * 30 )); [ $T -gt $T_MAX ] && T=$T_MAX
      guarded $SCREEN $K/webgl/run-webgl.sh final-$P 2.0.1 "$inc" $T > $O 2>&1; rc=$?
      cp -f $K/logs/webgl/final-$P.txt $F/$P.results 2>/dev/null; cp -f $K/logs/webgl/final-$P.txt.fails $F/$P.fails 2>/dev/null
      if [ -s $F/$P.results ]; then sum=$(python3 -I $K/webgl/summary.py $F/$P.results | head -1)
      else sum="NO RESULT (timeout ${T}s)"; fi;;
    sycl-*)
      local b=$K/build/sycl-cts/bin/${P#sycl-}; [ -x $b ] || { echo "no binary $b"; return 4; }
      cl_env
      guarded $SCREEN --term "SYCL-CTS ${P#sycl-}" timeout -k 10 $T_MAX $b > $O 2>&1; rc=$?
      sum=$(grep -aE '^(test cases|All tests passed)' $O | tail -1);;
    openvx-*)
      local s=${P#openvx-} impl=mivisionx; [ $M = mac ] && impl=mac
      local line; line=$(grep -E "^ \"$s " $K/openvx/run-cts.sh | sed 's/^ "//; s/"$//')
      cl_env
      # run-cts.sh in DIRECT mode: no queue (the caller holds the lock), output to logs/openvx-final-<impl>
      DIRECT=1 IMPL=$impl TAG=final T=$T_MAX SLICE="$line" guarded bash $K/openvx/run-cts.sh > $O 2>&1; rc=$?
      sum=$(grep -m1 "^SLICE" $O);;
    openxr-*)
      local g=${P#openxr-}; local c=${g#*-}; g=${g%%-*}
      local cli=$K/build/openxr-cts/src/conformance/conformance_cli/conformance_cli
      [ -s $F/openxr-chunk.$c ] || openxr_parts > /dev/null
      local tests; tests=$(paste -sd, $F/openxr-chunk.$c)
      guarded $SCREEN env XR_CLIENT_SECS=$((T_MAX - 30)) XR_EXTRA_ENV="KHR_MONADO_NO_REALTIME_PRIORITY=1" \
        $K/openxr/xr-run.sh final-$P bash -c "cd $(dirname $cli) && exec timeout -k 10 $((T_MAX - 40)) ./conformance_cli \"$tests\" -G $g --reporter console" > $O 2>&1; rc=$?
      cat $K/logs/openxr/final-$P.client.log >> $O 2>/dev/null
      sum=$(grep -aE '^(test cases|All tests passed)' $O | tail -1);;
    ktx-*)
      local c=${P#ktx-}; [ -s $F/ktx-chunk.$c ] || ktx_parts > /dev/null
      guarded $SCREEN --term "KTX $c" timeout -k 10 $T_MAX xargs -a $F/ktx-chunk.$c $K/ktx/ktxvk > $O 2>&1; rc=$?
      sum="PASS $(grep -c ^PASS $O) FAIL $(grep -c ^FAIL $O) UNSUPPORTED $(grep -c ^UNSUPPORTED $O) of $(wc -l < $F/ktx-chunk.$c)";;
    gltf-*)
      local be=${P#gltf-}; local c=${be#*-}; be=${be%%-*}
      [ -s $F/gltf-chunk.$c ] || gltf_parts > /dev/null
      mkdir -p $K/gltf/img-final
      (cd $K/src/glTF-Sample-Assets && guarded $SCREEN --term "glTF $be $c" timeout -k 10 $T_MAX \
        xargs -a $F/gltf-chunk.$c $K/gltf/gltfrender -a $be -o $K/gltf/img-final -s 512) > $O 2>&1; rc=$?
      sum="PASS $(grep -c ^PASS $O) FAIL $(grep -c ^FAIL $O) of $(wc -l < $F/gltf-chunk.$c)";;
    anari-*)
      local d=${P#anari-} W=$K/anari-cts-final; [ -d $W ] || cp -a $K/anari-cts $W
      guarded $SCREEN --term "ANARI CTS $d" timeout -k 10 $T_MAX env LD_LIBRARY_PATH=$K/inst/lib:${LD_LIBRARY_PATH:-} \
        HELIDE_GPU_SDL3_LIBRARY=/usr/lib/libSDL3.so.0 $K/build/anari/anariCts run $d --renderer default \
        --ambientRadiance 1 --workdir $W > $O 2>&1; rc=$?
      sum=$(tail -n 2 $O | tr '\n' ' ');;
    *) echo "unknown part $P"; return 4;;
  esac
  [ $rc = 97 ] || [ $rc = 96 ] && { echo "REFUSED $P: no desktop session"; return 4; }
  [ -e $K/logs/SUSPECT-final-$P ] && { echo "SUSPECT $P: V3D reset during the part"; return 3; }
  echo "rc=$rc ${KHR_KIT:-system} $(date +%FT%T) $sum" > $F/$P.done
  echo "PART $P $(cat $F/$P.done)"
}

case ${1:-} in
  list) list;;
  run) run "$2";;
  status) a=$(list); n=$(echo "$a" | wc -l); d=0; s=0
    for p in $a; do [ -e $F/$p.done ] && d=$((d+1)); [ -e $K/logs/SUSPECT-final-$p ] && s=$((s+1)); done
    echo "$M parts $n done $d suspected $s todo $((n-d-s))";;
  *) sed -n 2,16p "$0"; exit 4;;
esac

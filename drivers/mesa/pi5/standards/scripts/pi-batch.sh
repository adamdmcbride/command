#!/bin/bash
# Pi: every standards-lane GPU check in one step, each step time-boxed (default 15 min).
#   pi-batch.sh GLKIT OUT [steps]      steps default: "probes cl va es-msaa es-other es-tess"
# GLKIT is a kit dir under ~/claude-standards (egl.json + icd.json), e.g. kit-mv2.
# Every step holds ~/claude-gpu.lock (shared by all Pi GPU users) and runs without the desktop's
# DISPLAY/WAYLAND_DISPLAY/LD_PRELOAD. OpenCL-CTS runs in parts (cl1..cl4) so no lock hold passes ~15 min.
# Waits while any deqp/glcts runs; never installs anything; throwaway HOMEs inside OUT.
# Writes OUT/summary.txt with one verdict line per step.
set -u
P=$HOME/claude-standards; kit=$(cd "$1" && pwd); out=$2; steps=${3:-"probes cl1 cl2 cl3 cl4 va es-msaa es-other es-tess"}
box=${BOX:-900}; mkdir -p "$out"; out=$(cd "$out" && pwd); sum=$out/summary.txt; : >> "$sum"
note(){ echo "$(date -u +%FT%TZ) $*" | tee -a "$sum"; }
idle(){ while pgrep -a deqp >/dev/null || pgrep -a glcts >/dev/null; do note "waiting: $(pgrep -a 'deqp|glcts' | head -1)"; sleep 60; done; }
for s in $steps; do
  idle; note "start $s kit=$(basename "$kit")"; rc=0
  G="flock $HOME/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD"
  case $s in
    probes) $G timeout $box bash $P/pi-probes.sh "$kit" "$out/probes" > "$out/probes.log" 2>&1 || rc=$?
            note "probes rc=$rc $(grep -hE '^(tesscount|msinterp|msrtt|mvprobe|clgl|memobj|RESULT clgl|RESULT msrtt|RESULT memobj|RESULT snorm|RESULT esext|RESULT tessmulti)' "$out/probes.log" | tr '\n' ' ')";;
    cl*)    case $s in
              cl1) only='^(Compute Info|Basic|API|Compiler)$';;
              cl2) only='^(Common Functions|Geometric Functions|Relationals|Thread Dimensions|Atomics|Profiling|Events|Printf|Device Partitioning|Buffers|Images \(API Info\))$';;
              cl3) only='^(Half Ops|Select|Contractions|Subgroups|Mem \(Host Flags\)|C11 Atomics|Workgroups|Non Uniform Work Groups|SPIRV new|Device timer|cl_khr_semaphore)$';;
              cl5) only='^(Integer Ops|Math)$';;
              cl4) only='^Images \((Kernel Methods|Kernel 2D float|clCopyImage 2D|clReadWriteImage|clFillImage float|Samplerless)\)$';;
              *)   only=${CL_ONLY:-.};;
            esac
            ONLY=$only $G timeout $box bash $P/pi-cl.sh ${CLKIT:-$P/kit-cl} "$out/$s" "" 600 > "$out/$s.log" 2>&1 || rc=$?
            note "$s rc=$rc $(awk -F'\t' '{n[$2]++} END{for(k in n)printf "rc%s=%d ",k,n[k]}' "$out/$s/results.tsv" 2>/dev/null)";;
    va)     { $G timeout 300 bash $P/pi-va.sh 1280x720 60 main; $G timeout 300 bash $P/pi-va.sh 1920x1080 30 main10; } > "$out/va.log" 2>&1 || rc=$?
            note "va rc=$rc $(grep -h '^VA_HEVC' "$out/va.log" | tr '\n' ' ')";;
    es-*)   list=$P/lists/$s.txt
            $G timeout $box bash $P/cts/run-list.sh gl "$kit" "$list" "$out/$s" > "$out/$s.log" 2>&1 || rc=$?
            # A timeout stops run-list.sh only: stop the glcts/Xwayland/kwin it started for this OUT.
            [ $rc = 124 ] && for p in $(pgrep -f "$out/$s/part-"); do kill $p 2>/dev/null; done
            note "$s rc=$rc $(cat "$out/$s"/part-*.qpa 2>/dev/null | grep -o 'StatusCode="[A-Za-z]*"' | sort | uniq -c | tr -s ' \n' ' ')";;
    *)      note "unknown step $s";;
  esac
done
note "batch done"

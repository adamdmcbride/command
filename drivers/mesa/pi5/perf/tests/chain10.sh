#!/bin/bash
# Pi chain 10: where SGSR1 and EASU spend V3D time on v87 (copies of the upscaling session's harness, read-only use).
B=$HOME/claude-perf/up/bench; O=${RUN:-$HOME/claude-perf/chain10}; mkdir -p $O; cd $B
H=$(mktemp -d); export HOME=$H MESA_SHADER_CACHE_DISABLE=true VK_DRIVER_FILES=/home/steamos/claude-vk14/v87/icd.json
z=/sys/class/thermal/thermal_zone0; fan(){ for c in $z/cdev*; do [ "$(cat $c/type 2>/dev/null)" = pwm-fan ] && echo "fan=$(cat $c/cur_state)/$(cat $c/max_state) temp_mC=$(cat $z/temp)"; done; }
C1=cycle-count,compute-active-cycles,QPU-active,QPU-stalls,QPU-stalls-TMU,QPU-stalls-SFU,QPU-stalls-other,QPU-wait-bubble,QPU-ic-miss-bubble
C2=TMU-active-cycles,TMU-stalled-cycles,TMU-total-text-quads-access,TMU-cache-x4-stalled-cycles,L2T-TMU-read-hits,L2T-TMU-read-miss,core-memory-reads,core-memory-writes,AXI-read-wait-cycles,QPU-stalls-uniforms
echo "FAN_BEFORE $(fan)" | tee $O/log
for t in "sgsr1_f32 8" "easu_f16 8" "easu_f32 8" "fsr1_f16 16" "rcas_f32 8"; do set -- $t
  in=pictures/battle.bmp; p=0; [ $1 = rcas_f32 ] && { in=out-v87/battle-easu-f32.half; p=1; }
  ./upbench run out-v87/spv/$1.spv $in 1920 1080 $p $2 10 $O/$1.half 0.2 > $O/$1.txt 2>&1
  UPB_COUNTERS=$C1 ./upbench run out-v87/spv/$1.spv $in 1920 1080 $p $2 4 $O/$1-c1.half 0.2 | grep COUNTERS > $O/$1.c1
  UPB_COUNTERS=$C2 ./upbench run out-v87/spv/$1.spv $in 1920 1080 $p $2 4 $O/$1-c2.half 0.2 | grep COUNTERS > $O/$1.c2
  r=out-v87/battle-${1/fsr1_/fsr1easu-}; r=${r/sgsr1_/sgsr1-}; r=${r/easu_/easu-}; r=${r/rcas_/rcas-}.half
  echo "$1 $(grep -h GPU_MS $O/$1.txt) | $(grep -h STATS $O/$1.txt | cut -c1-220) | cmp $(./upbench cmp $r $O/$1.half /dev/null 2>&1 | tail -1)" | tee -a $O/log
  cat $O/$1.c1 $O/$1.c2 | tee -a $O/log
done
echo "FAN_AFTER $(fan)" | tee -a $O/log; rm -rf $H

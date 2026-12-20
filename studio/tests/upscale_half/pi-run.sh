#!/bin/bash
# Pi 5: build upbench and the shader variants, then time each FP32/FP16 pair and compare pixels.
#   pi-run.sh DIR [ICD_JSON]   DIR holds upbench.cpp, shaders/ and pictures/*.bmp; results go to DIR/out-TAG
# Run under the GPU lock and the fan rule:  flock ~/claude-gpu.lock command-fan-max -- pi-run.sh DIR
# ICD_JSON selects a private test driver (VK_DRIVER_FILES); without it the system V3DV is used.
set -euo pipefail
D=$(cd "$1" && pwd); ICD=${2:-}; TAG=${TAG:-system}; ITERS=${ITERS:-20}
O=$D/out-$TAG; rm -rf "$O"; mkdir -p "$O"
export HOME=$D/home; mkdir -p "$HOME"   # throwaway HOME: shader caches and the loader stay private
export MESA_SHADER_CACHE_DISABLE=true
[ -n "$ICD" ] && export VK_DRIVER_FILES=$ICD
cd "$D"
[ upbench -nt upbench.cpp ] || g++ -O2 -std=c++17 upbench.cpp -ldl -o upbench
S=shaders; B=$O/spv; mkdir -p "$B"
c() { glslangValidator -V --target-env vulkan1.2 -S comp "$@" >/dev/null || { glslangValidator -V --target-env vulkan1.2 -S comp "$@"; exit 1; }; }
c -DMODE_FSR_UPSCALE_FALLBACK $S/fsr1_godot.comp -o $B/fsr1_f32.spv
c -DMODE_FSR_UPSCALE_NORMAL   $S/fsr1_godot.comp -o $B/fsr1_f16.spv
for p in SGSR1 EASU RCAS; do l=$(echo $p | tr A-Z a-z)
  c -DPASS_$p          $S/command_upscale.comp -o $B/${l}_f32.spv
  c -DPASS_$p -DHALF   $S/command_upscale.comp -o $B/${l}_f16.spv
  c -DPASS_$p -DRELAXED $S/command_upscale.comp -o $B/${l}_mp.spv
done
fan() { command-fan-max status 2>/dev/null || cat /sys/class/thermal/cooling_device0/cur_state; }
echo "FAN_BEFORE $(fan)" | tee "$O/log"
run() { # name spv input pass tile -> out/name.half
  ./upbench run "$B/$2" "$3" 1920 1080 "$4" "$5" "$ITERS" "$O/$1.half" 0.2 > "$O/$1.txt" 2>&1 || { cat "$O/$1.txt"; return 1; }
  echo "$1 $(grep -h GPU_MS "$O/$1.txt") $(grep -h STATS "$O/$1.txt" | cut -c1-200)" | tee -a "$O/log"
}
for pic in ${PICS:-pictures/*.bmp}; do n=$(basename "$pic" .bmp)
  for v in f32 f16; do run "$n-fsr1easu-$v" fsr1_$v.spv "$pic" 0 16; done
  # RCAS sharpens the FP32 EASU picture in both precisions, so only RCAS differs.
  for v in f32 f16; do run "$n-fsr1rcas-$v" fsr1_$v.spv "$O/$n-fsr1easu-f32.half" 1 16; done
  for l in sgsr1 easu; do for v in f32 f16 mp; do run "$n-$l-$v" ${l}_$v.spv "$pic" 0 8; done; done
  for v in f32 f16 mp; do run "$n-rcas-$v" rcas_$v.spv "$O/$n-easu-f32.half" 1 8; done
  echo "FAN_DURING $(fan)" | tee -a "$O/log"
done
for f in "$O"/*-f16.half "$O"/*-mp.half; do r=${f%-*}-f32.half
  echo "$(basename "${f%.half}") $(./upbench cmp "$r" "$f" "${f%.half}-diff.bmp")" | tee -a "$O/log"
done
for f in "$O"/*.half; do ./upbench bmp "$f" "${f%.half}.bmp"; done
echo "FAN_AFTER $(fan)" | tee -a "$O/log"
echo PI_RUN_DONE

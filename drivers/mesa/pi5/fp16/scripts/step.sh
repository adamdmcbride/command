# Sourced by fp16.sh in the namespace after the kit is made: compile every upscale
# shader with this driver under the no-device shim, pairs on and off.
g++ -std=c++17 -O1 -I"$inc" "$R/kit-in/upbench.cpp" -ldl -o "$k/upbench" >&3 2>&1
mkdir -p "$log/ir"
for s in "$R"/kit-in/out-system/spv/*.spv; do n=$(basename "$s" .spv)
 for pairs in 1 0; do o="$log/ir/$n.pairs$pairs"
  if timeout 120 env LD_PRELOAD="$shim" MESA_SHADER_CACHE_DISABLE=true UPBENCH_ICD="$z/$vkpath" UPBENCH_COMPILE_ONLY=1 UPBENCH_IR="$o.txt" V3D_HALF_PAIRS=$pairs "$k/upbench" run "$s" "$R/kit-in/in.half" 1920 1080 0 8 1 /dev/null > "$o.out" 2>&1
  then echo "SHADER $n pairs=$pairs $(grep -h STATS "$o.out" | cut -c7-150)" >&3
  else echo "SHADER $n pairs=$pairs FAILED rc=$? $(tail -3 "$o.out" | tr "\n" " " | cut -c1-300)" >&3; fi
 done
done

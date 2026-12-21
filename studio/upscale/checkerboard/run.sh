#!/bin/bash
# Build and run the checkerboard prototype. One verdict line per part.
#   ./run.sh cpu            CPU reconstruction test (PSNR table)        -> CHECKERBOARD PASS/FAIL
#   ./run.sh gpu [N]        shaders + Vulkan check and timing, N passes -> VK_RESOLVE PASS/FAIL
#   ./run.sh all [N]        both
# OUT (default ./out) holds the build. Tools come from PATH or these variables:
#   GLSLANG   glslang or glslangValidator      SPIRV_VAL  spirv-val (optional)
#   VK_INCLUDE  directory holding vulkan/vulkan.h (default: system include path)
#   VK_LOADER   Vulkan loader to dlopen (default: libvulkan.so.1 / libvulkan.1.dylib)
# For GPU timings take the machine's GPU turn first (on the M5:
# ~/Developer/command-build/gpu-turn.sh take LANE ... release LANE).
set -uo pipefail
cd "$(dirname "$0")" || exit 1
MODE=${1:-all}
N=${2:-300}
case "$MODE" in cpu|gpu|all) ;; *) echo "expected cpu, gpu or all" >&2; exit 2;; esac
OUT=${OUT:-out}
CXX=${CXX:-c++}
mkdir -p "$OUT"
status=0

if [ "$MODE" = cpu ] || [ "$MODE" = all ]; then
	$CXX -std=c++20 -O2 -pthread -o "$OUT/cb_test" cb_test.cpp || exit 1
	"$OUT/cb_test" | tee "$OUT/cb_test.log" || status=1
	grep -Fxq "CHECKERBOARD PASS" "$OUT/cb_test.log" || status=1
fi

if [ "$MODE" = gpu ] || [ "$MODE" = all ]; then
	GLSLANG=${GLSLANG:-$(command -v glslang || command -v glslangValidator)}
	if [ -z "$GLSLANG" ]; then
		echo "VK_RESOLVE FAIL no glslang (set GLSLANG)"
		exit 1
	fi
	for s in checker_resolve.frag upscale_bilinear.frag fullscreen.vert; do
		"$GLSLANG" -V --target-env vulkan1.1 "../next/checkerboard/$s" -o "$OUT/$s.spv" > /dev/null || { echo "VK_RESOLVE FAIL $s"; exit 1; }
		VAL=${SPIRV_VAL:-$(command -v spirv-val)}
		[ -n "$VAL" ] && { "$VAL" --target-env vulkan1.1 "$OUT/$s.spv" || { echo "VK_RESOLVE FAIL spirv-val $s"; exit 1; }; }
	done
	INC=${VK_INCLUDE:+-I$VK_INCLUDE}
	$CXX -std=c++20 -O2 -pthread $INC -o "$OUT/vk_resolve" vk_resolve.cpp -ldl 2> "$OUT/vk_build.log" ||
		$CXX -std=c++20 -O2 -pthread $INC -o "$OUT/vk_resolve" vk_resolve.cpp || exit 1
	"$OUT/vk_resolve" "$OUT" "$N" | tee "$OUT/vk_resolve.log" || status=1
	grep -Fxq "VK_RESOLVE PASS" "$OUT/vk_resolve.log" || status=1
fi
exit $status

#!/bin/bash
# M5 guest: native (builder) spirv-as from KhronosGroup SPIRV-Tools source, for OpenCL-CTS
# test_compiler's SPIR-V assembly step.  Output: work/claude-intel-gl/spirv-tools/bin/spirv-as
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; S=$W/src; B=$W/spirv-tools-build
[ -d $S/SPIRV-Tools/external/spirv-headers ] || ln -sfn $S/SPIRV-Headers $S/SPIRV-Tools/external/spirv-headers
[ -e $B/build.ninja ] || cmake -G Ninja -S $S/SPIRV-Tools -B $B -DCMAKE_BUILD_TYPE=Release \
  -DSPIRV_SKIP_TESTS=ON -DSPIRV_WERROR=OFF -DSPIRV-Headers_SOURCE_DIR=$S/SPIRV-Headers > $B.setup.log 2>&1 || { tail -30 $B.setup.log; exit 1; }
ninja -C $B -j${JOBS:-5} spirv-as spirv-dis spirv-val > $B.build.log 2>&1 || { tail -30 $B.build.log; exit 1; }
mkdir -p $W/spirv-tools/bin; cp $B/tools/spirv-as $B/tools/spirv-dis $B/tools/spirv-val $W/spirv-tools/bin/
$W/spirv-tools/bin/spirv-as --version | head -2

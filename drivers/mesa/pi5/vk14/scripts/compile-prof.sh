#!/bin/bash
# Pi: perf profile of compiling Q2RTX's slowest shaders with kit $1 (compile only, no dispatch), under the lock.
K=${1:?kit}; D=/var/tmp/claude-rt/game/baseq2/shader_vkpt; O=~/claude-vk14/prof-$K; mkdir -p $O; H=$(mktemp -d)
for s in primary_rays.rgen.query.spv reflect_refract.rgen.query.spv physical_sky.comp.spv; do
  flock ~/claude-gpu.lock timeout -k 5 300 env -u LD_PRELOAD HOME=$H MESA_SHADER_CACHE_DISABLE=true SPVCOMP_RT=1 SPVCOMP_DIR=$D \
    perf record -F 499 -g -o $O/${s%%.*}.data ~/claude-vk14/$K/spvcomp ~/claude-vk14/$K/libvulkan_broadcom.so ~/claude-vk14/$K/spv $s 2>/dev/null | grep SPVCOMP
  perf report -i $O/${s%%.*}.data --no-children --stdio --sort symbol 2>/dev/null | grep -E "^ +[0-9]" | head -25
  perf report -i $O/${s%%.*}.data --children --stdio --sort symbol -g none 2>/dev/null | grep -E "^ +[0-9]" | grep -iE "nir_|vir_|v3d_|qpu_|ra_|schedule|spill|lower|opt" | head -30
done
rm -rf $H

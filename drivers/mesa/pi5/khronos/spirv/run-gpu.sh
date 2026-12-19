#!/bin/bash
# Pi: feeds every corpus list to spvpipe (V3DV) and, for corpus/opengl, to spvgl (GL_ARB_gl_spirv);
# one locked GPU run per list, on the driver KIT selects. Results: ~/claude-khronos/logs/spirv-<KIT>/<list>.txt
set -u
K=$HOME/claude-khronos; C=$K/spirv/corpus; O=$K/logs/spirv-${KIT:-next}; mkdir -p $O
for l in $C/*.list; do
  n=$(basename $l .list); [ -s $l ] || continue; grep -q '^TOTAL' $O/$n.txt 2>/dev/null && continue
  bin="$K/spirv/spvpipe auto"; [ $n = opengl ] && bin=$K/spirv/spvgl
  GPU_TIMEOUT=1100 $K/env/gpu.sh xargs -a $l $bin > $O/$n.txt 2> $O/$n.err
  echo "$n $(tail -1 $O/$n.txt)"
done

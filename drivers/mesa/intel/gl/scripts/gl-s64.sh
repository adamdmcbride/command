#!/bin/bash
# M5 guest: GL kit (GLES 1.1 on) of patches/series-s64 = series-mov + the shared samplers-64 pair
# (components/mesa/shared/mesa-core-max-samplers-64.patch, copied by the M3 to
# work/claude-intel-gl/s64-patches/ and staged here as lane/mesa-shared/; and
# shared/elk-crocus-samplers-64.patch).  Staged as gl64-series-s64-stage.  Then sizeof(gl_context)
# before/after the generic patch (same build dir, headers of HEAD~2 vs HEAD).
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts; M=$W/mesa
# lane/mesa-shared is synced from the repo's components/mesa/shared (sync.sh)
SERIES=series-s64 bash $L/apply-series.sh | tail -3
JOBS=4 bash $L/build-gl.sh 2>&1 | grep -E "NINJA|FAILED|error" | head -12
rm -rf $W/gl64-series-s64-stage; mv $W/gl64-stage $W/gl64-series-s64-stage
echo "GLKIT s64 done $(git -C $M log --oneline -1)"
# sizeof(struct gl_context): compile a probe with context.c's flags, first against the
# pre-generic-patch headers (HEAD~2), then against HEAD.
B=$W/gl64; T=$W/s64-sizeof-$$; rm -rf $T; mkdir -p $T/old
CMD=$(python3 -c "
import json,sys
for e in json.load(open('$B/compile_commands.json')):
    if e['file'].endswith('src/mesa/main/context.c'): print(e['command']); break")
cat > $T/probe.c <<'PROBE'
#include "main/mtypes.h"
char gl_context_size[sizeof(struct gl_context)];
char gl_program_size[sizeof(struct gl_program)];
char shader_info_size[sizeof(struct shader_info)];
PROBE
git -C $M archive HEAD~2 src include | tar -x --no-same-owner --no-same-permissions -C $T/old
size() { (cd $B && eval "$(echo "$CMD" | sed -e "s# -o [^ ]*# -o $T/p.o#" -e "s# -c [^ ]*# -c $T/probe.c#" -e "s# -MD -MQ [^ ]* -MF [^ ]*##" -e "s#$1#$2#g")") && \
  readelf -sW $T/p.o | awk '$8 ~ /_size$/ {printf "%s=%s ", $8, $3} END {print ""}'; }
echo "SIZEOF after:  $(size XNOMATCHX XNOMATCHX)"
echo "SIZEOF before: $(size '\.\./mesa/src' "$T/old/src")"

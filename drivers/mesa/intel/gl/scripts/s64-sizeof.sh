#!/bin/bash
# M5 guest: the sizeof part of gl-s64.sh alone (tree already at series-s64).
set -uo pipefail
W=/mnt/command-os/work/claude-intel-gl; M=$W/mesa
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
rm -rf $T 2>/dev/null; :

#!/bin/bash
# Pi chain 16 (R-0686, Gaming Mode): game A/B on d11, d10, d9 through the Pi session's harness (tests/gm.sh), GLES path
# (harness default). Split from chain16b so each unit stays under 19 minutes.
C=$HOME/claude-perf; O=${RUN:-$C/chain16}; mkdir -p $O
for r in d11:$C/pfx-d11 d10:$C/pfx-d10 d9:$C/pfx-d9; do [ -e $O/STOP ] && { echo "STOP present"; exit 0; }; $C/tests/gm.sh ${r%%:*} ${r#*:} $O; done

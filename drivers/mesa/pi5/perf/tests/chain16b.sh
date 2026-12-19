#!/bin/bash
# Pi chain 16b (R-0686, Gaming Mode): game A/B on prefix-next (/opt/command-os/mesa-command) and old /usr, as chain16.
C=$HOME/claude-perf; O=${RUN:-$C/chain16b}; mkdir -p $O
for r in sys:/opt/command-os/mesa-command usr:/usr; do [ -e $O/STOP ] && { echo "STOP present"; exit 0; }; $C/tests/gm.sh ${r%%:*} ${r#*:} $O; done

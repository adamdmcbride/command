#!/bin/bash
# Pi chain 15: five-build game A/B (old /usr/lib, prefix-next, d9 = Pi5-next dev, d10 = d9 -mcpu=cortex-a76, d11 = d10 without perfetto).
C=$HOME/claude-perf; AB_ORDER="${AB5:-usr4:/usr sys4:/opt/command-os/mesa-command d9a:$C/pfx-d9 d10a:$C/pfx-d10 d11a:$C/pfx-d11}" exec $C/tests/chain12.sh

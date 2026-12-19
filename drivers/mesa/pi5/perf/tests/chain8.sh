#!/bin/bash
# Pi chain 8: cached GPU memory type (d8 = vk14 0001-0042 + vkvideo + host-cached change) against d6 (same stack without the change).
P=$HOME/claude-perf
$P/tests/pi-cts-vk.sh $P/lists/wmel.txt $P/chain8 d6=$P/d6/kit d8=$P/d8/kit

#!/bin/bash
# Pi chain 9: dEQP-VK.memory.* and api.object_management/info memory groups, d6 against d8.
P=$HOME/claude-perf
cat $P/lists/memory.txt $P/lists/objmem.txt > $P/lists/mem-all.txt
grep -hE "^dEQP-VK.compute.pipeline.(indirect_dispatch|zero_initialize_workgroup_memory)\." $HOME/cts-combined/suite/vk-default/*.txt >> $P/lists/mem-all.txt
$P/tests/pi-cts-vk.sh $P/lists/mem-all.txt ${RUN:-$P/chain9} d6=$P/d6/kit d8=$P/d8/kit

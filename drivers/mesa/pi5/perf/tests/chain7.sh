#!/bin/bash
# Pi chain 7: compute CTS list on the Vulkan lane's v87 kit (read-only) and on sys, for the NotSupported share.
P=$HOME/claude-perf
$P/tests/pi-cts-vk.sh $P/lists/compute.txt $P/chain7 v87=$HOME/claude-vk14/v87 sys=/opt/command-os/mesa-command

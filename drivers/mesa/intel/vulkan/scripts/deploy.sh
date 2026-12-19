#!/bin/bash
# deploy.sh VN : copy the M5 build + tools + shaders + scripts to command-mbp:~/claude-intel-vk
set -e
v=$1; S=/private/tmp/claude-501/s/452722004588/scratchpad/dep; V=~/Developer/Command-OS-worktrees/intel-vk/components/intel/mesa/vulkan
R=m5:Developer/command-build/command-os/work/claude-intel-vk; C="ssh -F $HOME/.ssh/command_mbp.conf"
rm -rf $S; mkdir -p $S/$v $S/tools
scp -q $R/b64/src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so $S/$v/
rsync -a $R/tools/bin $S/tools/
rsync -a $V/tools/shaders $S/tools/
rsync -a -e "$C" $S/ command-mbp:claude-intel-vk/
rsync -a -e "$C" $V/scripts/gpurun.sh $V/scripts/run-tests.sh $V/scripts/run-batch.sh $V/scripts/run-inner.sh $V/scripts/cts.sh $V/scripts/cts-sum.sh $V/scripts/spv-crash.sh $V/scripts/cts-parts.sh $V/scripts/session-env.sh $V/scripts/show.sh $V/scripts/game.sh $V/scripts/full-cts.sh command-mbp:claude-intel-vk/bin/
sha256sum $S/$v/libvulkan_intel_hasvk.so 2>/dev/null || shasum -a 256 $S/$v/libvulkan_intel_hasvk.so

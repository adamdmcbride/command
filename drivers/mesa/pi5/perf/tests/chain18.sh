#!/bin/bash
# Pi chain 18: supergroup correctness for work-group sizes that do not divide 16 (OpenCL lane's sgd probe, Vulkan twin),
# on builds without and with perf 0001/0002.
C=$HOME/claude-perf; T=$C/tests; mkdir -p ${RUN:-$C/chain18}; H=$(mktemp -d)
mk(){ printf '{"file_format_version":"1.0.1","ICD":{"api_version":"1.3.370","library_path":"%s"}}\n' "$2" > $H/$1.json; }
mk sys /opt/command-os/mesa-command/lib/libvulkan_broadcom.so; mk d0 $C/d0/kit/libvulkan_broadcom.so; mk d1 $C/d1/kit/libvulkan_broadcom.so
mk d3 $C/d3/kit/libvulkan_broadcom.so; mk v87 $HOME/claude-vk14/v87/libvulkan_broadcom.so
[ -e $HOME/claude-vk14/v87/libvulkan_broadcom.so ] || mk v87 "$(grep -o '"library_path": *"[^"]*' $HOME/claude-vk14/v87/icd.json | sed 's/.*"//')"
for k in sys d0 d1 d3 v87; do for L in 9 19 39 7 24 48 64 3; do for N in 1000 7; do
  echo "$k $(HOME=$H MESA_SHADER_CACHE_DISABLE=true VK_DRIVER_FILES=$H/$k.json timeout 60 $T/sgdvk $T/sgdvk.spv $L $N 2>&1 | tail -1)"; done; done; done | tee ${RUN:-$C/chain18}/sgd.txt
rm -rf $H

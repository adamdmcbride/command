#!/bin/bash
# Compile the measured shaders to SPIR-V (no GPU needed). Run in the shaders folder.
set -e
G="glslangValidator -V --target-env vulkan1.1 -I."
o(){ $G "$@" >/dev/null || { $G "$@"; exit 1; }; }
o -S vert fullscreen.vert -o ../fullscreen.vert.spv
for st in comp frag; do
  d=; [ $st = frag ] && d=-DFRAGMENT
  o -S $st $d spatial.glsl -o ../bilinear.$st.spv
  o -S $st $d -DSGSR1 spatial.glsl -o ../sgsr1.$st.spv
  o -S $st $d -DFUSED spatial.glsl -o ../post.$st.spv
  o -S $st $d -DFUSED -DSGSR1 spatial.glsl -o ../sgsr1_fused.$st.spv
done
for p in 2cs 3cs; do
  o sgsr2_${p}_convert.comp -o ../sgsr2_${p}_convert.spv
  o sgsr2_${p}_upscale.comp -o ../sgsr2_${p}_upscale.spv
  o -DFUSED sgsr2_${p}_upscale.comp -o ../sgsr2_${p}_upscale_fused.spv
done
o sgsr2_3cs_activate.comp -o ../sgsr2_3cs_activate.spv
o sgsr2_2fs_convert.frag -o ../sgsr2_2fs_convert.spv
o sgsr2_2fs_upscale.frag -o ../sgsr2_2fs_upscale.spv
echo SPV_OK

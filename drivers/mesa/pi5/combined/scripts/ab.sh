#!/usr/bin/env bash
# Pi: A/B of Codex's tested driver (kit-pi5) and the combined driver (kit-combined). Nothing installed.
set -u
C=$HOME/claude-combined; L=$C/lists; mkdir -p $L; rm -rf $C/ab; mkdir -p $C/ab
M=$C/glcts/gl_cts/data/mustpass
grep -v -E '^KHR-GL40\.(packed_pixels|fragment_shading_rate|pixelstoragemodes|texture_swizzle)\.' $M/gl/khronos_mustpass/main/gl40-main.txt >$L/gl.txt
grep -E '^GTF-GL40\.gtf(32|33|40)\.' $M/gl/khronos_mustpass/main/gl40-gtf-main.txt >>$L/gl.txt
cat $M/gles/khronos_mustpass/main/gles32-khr-main.txt >$L/es.txt
grep -E '^KHR-GLES31\.core\.(arrays_of_arrays|tessellation_shader|geometry_shader|sample_variables|shader_multisample_interpolation|shader_storage_buffer_object|draw_indirect)\.' $M/gles/khronos_mustpass/main/gles31-khr-main.txt >>$L/es.txt
grep -E '^dEQP-GLES31\.functional\.(tessellation|geometry_shading|tessellation_geometry_interaction)\.' $M/gles/aosp_mustpass/main/gles31-main.txt >>$L/es.txt
awk 'NR%20==1' $HOME/cts-combined/runs/f03/cases.txt >$L/vk.txt
wc -l $L/*.txt
for k in kit-pi5 kit-combined; do
  bash $C/run-list.sh gl $C/$k $L/gl.txt $C/ab/$k-gl --deqp-gl-config-name=rgba8888d24s8ms0 --deqp-surface-width=64 --deqp-surface-height=64
  bash $C/run-list.sh gl $C/$k $L/es.txt $C/ab/$k-es --deqp-gl-config-name=rgba8888d24s8ms0 --deqp-surface-width=256 --deqp-surface-height=256
done
bash $C/run-list.sh vk $C/kit-combined $L/vk.txt $C/ab/kit-combined-vk
touch $C/ab/ALL_DONE

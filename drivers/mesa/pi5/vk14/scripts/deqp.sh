#!/bin/bash
# M3: run a targeted dEQP-VK list on the Pi against this lane's kit ~/claude-vk14/RUN (copied by
# pi.sh). Lists are made from the suite's vk-default/*.txt by lists() below (reproducible).
# Uses a copy of ~/claude-combined/run-list.sh (absolute paths, throwaway HOME) (private kwin --virtual + Xwayland, fan at max through command-fan-max, resumes
# after crashes). Each call holds flock ~/claude-gpu.lock for at most 19 minutes (hard timeout; any waiting
# for other CTS runs happens before flock, never inside it); run it again
# with the same RUN and LIST to continue. Results: ~/claude-vk14/RUN/deqp-LIST/ on the Pi.
#   deqp.sh RUN LIST        LIST: descidx dibuf dsrand drawcount mviewport robust2 deriv bc clip clock xfb cond descidx unused cmat binary wwf view3d clipcull vplayer vidyn fatomic ubounsized legacyva eds3 dclamp texoff zdiv pstats minred f64f16 gprio wmel rq rt (V3DV_RT=1) tess geom comp
#   deqp.sh RUN LIST sum    summary of the results so far
#   CASE=dEQP-VK.x.y deqp.sh RUN one     one case; IMG=1 logs images and shader sources,
#   ENV="VAR=v ..." adds driver environment (results in deqp-one, replaced each run)
set -euo pipefail
RUN=$1; L=$2; MODE=${3:-run}; CASE=${CASE:-}; IMG=${IMG:-0}; ENV=${ENV:-}
ssh pi5-command "bash -s" <<EOF
set -euo pipefail
A=~/cts-combined/suite/vk-default; D=~/claude-vk14/lists; mkdir -p \$D; cd \$D
case $L in
  drawcount) grep -h "draw_indirect_count\|indirect_draw_count" \$A/draw.txt ;;
  mviewport) grep -rh "viewport" \$A/draw.txt \$A/geometry.txt \$A/pipeline | grep -i "viewport_index\|multi_viewport\|viewportindex" ;;
  robust2) grep -h "robustness2" \$A/robustness.txt | grep -i "vertex\|null_descriptor" | grep -i "vert" | awk "NR%6==0" ;;
  deriv) grep -h "derivatives" \$A/*.txt | grep -i compute ;;
  bc) { grep -h "texture\.compressed.*bc[1-7]" \$A/texture.txt;
        grep -h "copy_and_blit\.core.*bc[4-7]" \$A/api.txt | awk "NR%8==0";
        grep -h "api\.info.*bc[1-7]" \$A/api.txt; } ;;
  clip) grep -h "clip_distance\|cull_distance" \$A/clipping.txt ;;
  clock) grep -h "shader_clock" \$A/*.txt ;;
  xfb) { grep -v primitives_generated_query \$A/transform-feedback.txt | awk "NR%10==0";
         grep primitives_generated_query \$A/transform-feedback.txt | awk "NR%300==0"; } ;;
  cond) cat \$A/conditional-rendering.txt ;;
  descidx) cat \$A/descriptor-indexing.txt ;;
  dibuf) { grep -h "descriptor_indexing" \$A/ubo.txt \$A/ssbo.txt; grep -h "uniform_descriptor_indexing" \$A/subgroups.txt; } ;;
  dsrand) grep -h "descriptorset_random" \$A/binding-model.txt | grep "\.uab\." | awk "NR%40==0" ;;
  unused) grep -h "unused_attachments" \$A/renderpasses.txt | awk "NR%5==0" ;;
  cmat) grep -h "compute\.pipeline\.cooperative_matrix" \$A/compute.txt | grep -v "\.nv\." | awk "NR%40==0" ;;
  binary) grep -rh "pipeline_binary" \$A/pipeline \$A/api.txt ;;
  view3d) grep -rh "2d_view_of_3d\|sliced_view_of_3d\|view_of_3d" \$A | awk "NR%2==0" ;;
  vplayer) grep -rh "shader_viewport_index\|shader_layer\|viewport_index_layer\|output_layer\|output_viewport" \$A | awk "NR%2==0" ;;
  clipcull) grep -h "clip_cull\|cull_distance" \$A/clipping.txt ;;
  wwf) grep -h "without_format" \$A/image/store.txt \$A/image/load-store.txt \$A/image/load-store-lod.txt 2>/dev/null | awk "NR%3==0" ;;
  vidyn) grep -rh "vertex_input" \$A | grep -i "dynamic" | awk "NR%3==0" ;;
  fatomic) { grep -rh "atomic_operations.*float32\|atomic_float" \$A/glsl.txt \$A/spirv-assembly.txt 2>/dev/null | awk "NR%4==0";
             grep -rh "atomic_operations.*r32f" \$A/image/*.txt 2>/dev/null | awk "NR%8==0"; } ;;
  ubounsized) grep -rh "unsized" \$A | grep -i "ubo\|uniform" | awk "NR%4==0" ;;
  legacyva) grep -rh "legacy_vertex_attributes" \$A/pipeline/monolithic | awk "NR%20==0" ;;
  eds3) grep -rh "extended_dynamic_state" \$A/pipeline/monolithic | grep -i "polygon_mode\|provoking\|color_write_mask\|sample_mask\|depth_clamp\|depth_clip\|line_raster" | awk "NR%2==0" ;;
  dclamp) grep -rh "depth_clamp_control\|clamp_control" \$A ;;
  modlin) grep -rh "drm_format_modifiers" \$A | awk "NR%2==0" ;;
  mvgs) grep -rh "multiview" \$A | grep -i "geom" ;;
  texoff) { grep -rh "api.buffer_view\|texture.texel_buffer" \$A; grep -rh "robustness" \$A | grep texel | awk "NR%4==0"; grep -rh "image.load_store" \$A | grep "buffer" | awk "NR%10==0"; } ;;
  zdiv) grep -rh "divisor_0\|zero_divisor" \$A | awk "NR%10==0" ;;
  dicore) grep -h "input_attachment\|misc_common_nonuniform_index_arraysize_8\|sampler_after_bind_in_loop" \$A/descriptor-indexing.txt ;;
  pstats) grep -h "statistics_query" \$A/query-pool.txt | awk "NR%20==0" ;;
  minred) grep -rh "_reduce\." \$A/pipeline/monolithic* | awk "NR%50==0" ;;
  f64f16) grep -hE "compute\.(fconvert\.float(64_to_float16|16_to_float64)|convertstof\.int16_to_float64|convertftos\.float64_to_int16|convertftou\.float64_to_uint16|convertutof\.uint16_to_float64)" \$A/spirv-assembly.txt ;;
  gprio) grep -hE "device_init\.create_device_global_priority|global_priority_query" \$A/api.txt ;;
  wmel) grep -h "workgroup_memory_explicit_layout\." \$A/compute.txt | grep -v "\.zero\." | awk "/scalar/ ? NR%3==0 : NR%10==0" ;;
  rq) grep -vE "opacity_micromap|position_fetch" \$A/ray-query.txt | awk "/acceleration_structures/ ? NR%40==0 : 1" ;;
  rt) grep -vE "opacity_micromap|position_fetch|linear_swept|\.ser\." \$A/ray-tracing-pipeline.txt | awk "/acceleration_structures/ ? NR%40==0 : NR%3==0" ;;
  tess) cat \$A/tessellation.txt ;;
  geom) cat \$A/geometry.txt ;;
  comp) grep -v "cooperative_matrix\|workgroup_memory_explicit_layout" \$A/compute.txt | awk "NR%60==0" ;;
  # caps evidence lists (GRAPH_CAPS_FORMAT.md: a feature token needs its dEQP group clean on the kit)
  sga) grep -h "subgroups\.arithmetic\.compute\." \$A/subgroups.txt | awk "NR%20==0" ;;
  sgaf) grep -h "subgroups\.arithmetic\.graphics\." \$A/subgroups.txt | awk "NR%20==0" ;;
  sgb) grep -hE "subgroups\.ballot[a-z_]*\.compute\." \$A/subgroups.txt | awk "NR%8==0" ;;
  sgbf) grep -hE "subgroups\.ballot[a-z_]*\.graphics\." \$A/subgroups.txt | awk "NR%4==0" ;;
  sgv) grep -h "subgroups\.vote\.compute\." \$A/subgroups.txt ;;
  sgvf) grep -hE "subgroups\.vote\.(graphics|frag_helper)\." \$A/subgroups.txt ;;
  tsem) grep -h "timeline_semaphore" \$A/synchronization.txt \$A/synchronization2.txt | awk "NR%200==0" ;;
  bda) grep -h "buffer_device_address" \$A/binding-model.txt | awk "NR%40==0" ;;
  imgatom) grep -h "atomic_operations" \$A/image/*.txt | grep -E "r32ui|r32i\b" | awk "NR%10==0" ;;
  vmm) awk "NR%100==0" \$A/memory-model.txt ;;
  vps) grep -h "\.vert\$" \$A/memory-model.txt | awk "NR%40==0" ;;
  dres) grep -h "depth_stencil_resolve" \$A/renderpasses.txt | awk "NR%150==0" ;;
  mview) awk "NR%5==0" \$A/multiview.txt ;;
  f16) { grep -h "float16" \$A/spirv-assembly.txt \$A/glsl.txt | awk "NR%20==0"; grep -h "16bit_storage" \$A/*.txt | awk "NR%20==0"; } ;;
  f64) grep -h "float64" \$A/spirv-assembly.txt \$A/glsl.txt | awk "NR%40==0" ;;
  i64) grep -h "int64" \$A/spirv-assembly.txt | awk "NR%30==0" ;;
  mdi) grep -h "multi_draw\|indirect_draw" \$A/draw.txt | awk "NR%200==0" ;;
  dynr) grep -h "dynamic_rendering" \$A/renderpasses.txt \$A/draw.txt | awk "NR%400==0" ;;
  etc2) grep -h "texture\.compressed.*etc2\|texture\.compressed.*eac" \$A/texture.txt | awk "NR%2==0" ;;
  astc) grep -h "texture\.compressed.*astc" \$A/texture.txt | grep -v sfloat | awk "NR%4==0" ;;
  one) [ "$MODE" = run ] && rm -rf ~/claude-vk14/$RUN/deqp-one; echo "$CASE" ;;
  *) echo "unknown list $L"; exit 2 ;;
esac > $L.txt || true
test -s $L.txt || { echo "empty list $L"; exit 2; }
out=~/claude-vk14/$RUN/deqp-$L
if [ "$MODE" = sum ]; then
  test -d \$out || { echo "no results"; exit 0; }
  cat \$out/part-*.qpa 2>/dev/null | grep -a '<Result StatusCode' | sed 's/.*StatusCode="\([A-Za-z]*\)".*/\1/' | sort | uniq -c
  grep -a -B30 'StatusCode="Fail"\|StatusCode="Crash"\|StatusCode="Timeout"' \$out/part-*.qpa 2>/dev/null | grep -a '#beginTestCaseResult' | sed 's/.*#beginTestCaseResult //' | head -40 || true
  test -s \$out/crashes.txt && { echo crashes:; head \$out/crashes.txt; } || true
  test -e \$out/DONE && echo "DONE \$(wc -l < $L.txt) cases" || echo "not finished"
  exit 0
fi
# private copy of the runner with absolute paths, so it runs under a throwaway HOME
sed -e 's#\\\$HOME/cts-combined#/home/steamos/cts-combined#g' -e 's#"\\\$here/cts-state.py"#/home/steamos/claude-combined/cts-state.py#g' \
  -e 's#^fan_max(){.*#fan_max(){ :; }#' -e 's#^fan_auto(){.*#fan_auto(){ :; }#' \
  ~/claude-combined/run-list.sh > ~/claude-vk14/run-list.sh
# the fan is held at max only by command-fan-max (owner rule): the copy must not set it
grep -q 'sudo' ~/claude-vk14/run-list.sh && { echo "run-list copy still sets the fan"; exit 2; }
[ "$IMG" = 1 ] && sed -i -e 's/--deqp-log-images=disable/--deqp-log-images=enable/' \
  -e 's/--deqp-log-shader-sources=disable/--deqp-log-shader-sources=enable/' ~/claude-vk14/run-list.sh
chmod +x ~/claude-vk14/run-list.sh
extra="$ENV"; case "$L" in descidx|dibuf|dsrand|dicore) extra="V3DV_DESCRIPTOR_INDEXING=1 $ENV";; rq|rt) extra="V3DV_RT=1 $ENV";; esac
echo "$L: \$(wc -l < $L.txt) cases"
# wait until no other CTS process runs (up to 90 min) BEFORE taking the lock; inside the lock
# only the run itself, under a hard 19-minute timeout
for i in \$(seq 180); do pgrep -x deqp-vk >/dev/null || pgrep -x glcts >/dev/null || break; sleep 30; done
flock ~/claude-gpu.lock command-fan-max -- timeout -k 10 1140 env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \$extra HOME=\$(mktemp -d) bash -c '
  pgrep -x deqp-vk >/dev/null || pgrep -x glcts >/dev/null && { echo PI_BUSY; exit 8; }
  /home/steamos/claude-vk14/run-list.sh vk /home/steamos/claude-vk14/$RUN '\$D/$L.txt' '\$out'' || echo "rc=\$? (124: 19-minute cap, run again to continue)"
tail -n 3 \$out/run.log
EOF

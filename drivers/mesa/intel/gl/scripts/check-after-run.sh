#!/bin/bash
# Mac (inside mac-gpu.sh, after the R-0687 run): small targeted checks only.
#  1. vec3race fix variants A (clkit-hdrA) and B (clkit-subB) vs baseline cld13b: clprobe vec3race, vec3conv, all
#  2. samplers64 probe on kg-series-s64 (+ kg-series-mov baseline)
#  3. AMD_gpu_shader_half_float piglit group with waffle-gbm on kg-series-f16
#  4. far-loop pads: glprobe farloop/farloop_vs (kg-series-far), clprobe farloop + SIMD32 (clkit-far)
#  5. series-next integration: clprobe all, glprobe samplers64/farloop/farloop_vs
S=$HOME/claude-intel-gl/scripts; B=$HOME/claude-intel-gl/bin-new
for k in cld13b clkit-hdrA clkit-subB; do
  echo "== CL kit $k"; export KIT=$HOME/claude-intel-gl/$k
  for t in vec3race vec3conv; do timeout 300 $S/cl-run.sh $B/clprobe $t 2>&1 | grep -E "^(PASS|FAIL)|wrong|zero"; done
  timeout 400 $S/cl-run.sh $B/clprobe 2>&1 | grep -E "^(FAIL|RESULT)"
done
echo "== cld14 generic (0016)"; export KIT=$HOME/claude-intel-gl/cld14
timeout 120 $S/cl-run.sh $B/clprobe generic 2>&1 | grep -vE "^=== Rusticl|^extensions|^OpenCL C feat"
(cd $HOME/claude-intel-gl/cts-bin && timeout 600 $S/cl-run.sh ./test_generic_address_space 2>&1 | tail -25)
for k in kg-series-s64 kg-series-mov; do echo "== GL kit $k samplers64"; KIT=$HOME/claude-intel-gl/$k bash -c ". $S/kit-env.sh; EGL_PLATFORM=surfaceless timeout 60 $HOME/claude-intel-gl/bin-s64/glprobe samplers64 2>&1 | tail -4"; done
echo "== fp16 piglit (gbm)"; KIT=$HOME/claude-intel-gl/kg-series-f16 PIGLIT_WAFFLE=gbm $S/piglit-run.sh f16o-gbm opengl -t amd_gpu_shader_half_float
KIT=$HOME/claude-intel-gl/kg-series-f16 PIGLIT_WAFFLE=gbm $S/piglit-run.sh f16p-gbm glslparser -t amd_gpu_shader_half_float
# 4. far-loop pads (shared elk-gfx7-far-loop-pads, sha c33c8814): ~20.8K-instruction loop body, divergent trip count.
#    kg-series-far: SIMD16 CS (farloop) and vec4 VS (farloop_vs); clkit-far: CL kernel default and forced SIMD32.
#    Without pads (kg-series-final / clkit-final) the same shaders fail to compile ("too large to encode its jumps").
F=$HOME/claude-intel-gl/bin-far
for t in farloop farloop_vs; do echo "== GL kit kg-series-far $t"; KIT=$HOME/claude-intel-gl/kg-series-far bash -c ". $S/kit-env.sh; EGL_PLATFORM=surfaceless timeout 300 $F/glprobe $t 2>&1 | grep -E \"^(PASS|FAIL)|wrong|Failed\""; done
export KIT=$HOME/claude-intel-gl/clkit-far
echo "== CL kit clkit-far farloop"; timeout 300 $S/cl-run.sh $F/clprobe farloop 2>&1 | grep -E "^(PASS|FAIL)|wrong|Failed"
echo "== CL kit clkit-far farloop SIMD32"; INTEL_SIMD_DEBUG=cs32 timeout 300 $S/cl-run.sh $F/clprobe farloop 2>&1 | grep -E "^(PASS|FAIL)|wrong|Failed"
# 5. series-next (every held patch stacked): one integration pass on its kits.
echo "== series-next CL (clkit-next) all"; KIT=$HOME/claude-intel-gl/clkit-next timeout 600 $S/cl-run.sh $F/clprobe 2>&1 | grep -E "^(FAIL|RESULT)"
for t in samplers64 farloop farloop_vs; do echo "== series-next GL (kg-series-next) $t"; KIT=$HOME/claude-intel-gl/kg-series-next bash -c ". $S/kit-env.sh; EGL_PLATFORM=surfaceless timeout 300 $F/glprobe $t 2>&1 | grep -E \"^(PASS|FAIL)|wrong|Failed\""; done

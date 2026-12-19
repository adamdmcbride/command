#!/bin/bash
# Mac, CPU only (no GPU: the Intel noop drm shim fakes the i915 device): compile every probe shader with two kits and
# diff the assembly.  ab-asm.sh GLKIT_A GLKIT_B CLKIT_A CLKIT_B OUTDIR
set -u
S=$HOME/claude-intel-gl/scripts; O=${5:-$HOME/claude-intel-gl/ab}; mkdir -p $O
SH=$HOME/claude-intel-gl/shim/libintel_noop_drm_shim_video.so
GLT="int64_cs int64_vs image1darray_vs image1darray_cs texoffset_vs texoffset_cs tex3d_offset tess fp64_indirect subgroup_cs sample_locations interlock float_atomics srgb_rg8 samplers64 farloop farloop_vs"
CLT="vadd bytes vload3 atomics local two_buffers subbuffer int64 fp64 fp64fma bigbuf image manyimages fatomics f64conv vec3conv vec3race farloop"
run() {  # side kitvar tool test
  env LD_PRELOAD=$SH INTEL_STUB_GPU_DEVICE_ID=0x0a2e MESA_SHADER_CACHE_DISABLE=true INTEL_DEBUG=vs,tcs,tes,gs,fs,cs,color=never \
      GLPROBE_COMPILE_ONLY=1 EGL_PLATFORM=surfaceless "$@" 2>&1 | grep -vE "^(PASS|FAIL|RESULT)|wrong|got 0x|blake3|compiled only|cycles|Compacted|^device|^platform|^extensions|^OpenCL C|^address|^images" 
}
for side in A B; do
  [ $side = A ] && { G=$1; C=$3; } || { G=$2; C=$4; }
  [ -n "${CLONLY:-}" ] || for t in $GLT; do KIT=$HOME/claude-intel-gl/$G bash -c ". $S/kit-env.sh; $(declare -f run); SH=$SH; run timeout 300 $HOME/claude-intel-gl/bin-far/glprobe $t" > $O/gl-$t.$side 2>&1; done
  for t in $CLT; do KIT=$HOME/claude-intel-gl/$C bash -c "$(declare -f run); SH=$SH; run timeout 300 $S/cl-run.sh $HOME/claude-intel-gl/bin-far/clprobe $t" > $O/cl-$t.$side 2>&1; done
  KIT=$HOME/claude-intel-gl/$C bash -c "$(declare -f run); SH=$SH; INTEL_SIMD_DEBUG=cs32 run timeout 300 $S/cl-run.sh $HOME/claude-intel-gl/bin-far/clprobe farloop" > $O/cl-farloop32.$side 2>&1
done
for f in $O/*.A; do b=${f%.A}.B; n=$(grep -c "" $f); if cmp -s $f $b; then echo "SAME $(basename ${f%.A}) ($n lines)"; else echo "DIFF $(basename ${f%.A}) ($n lines, $(diff $f $b | grep -c "^[<>]") changed)"; fi; done

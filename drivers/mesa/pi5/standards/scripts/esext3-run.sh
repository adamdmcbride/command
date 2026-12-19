#!/bin/bash
# Pi (caller holds the GPU lock): esext3 probe (QCOM_alpha_test, EXT_multisampled_compatibility,
# EXT_debug_marker) on kit-f27, kit-f26 for contrast, and the esreg regression check on kit-f27.
# Surfaceless (draws into FBOs); R-0684: launched in a visible konsole on kde02 by esext3-queue.sh.
P=$HOME/claude-standards
rs() { dmesg | grep -c "v3d.*Resetting GPU"; }
R0=$(rs)
withkit() { local k=$P/$1; shift; local t; t=$(mktemp -d /tmp/cstd-e3-XXXX)
  timeout -k 5 ${BOXT:-120} env HOME=$t MESA_SHADER_CACHE_DISABLE=true LD_LIBRARY_PATH=$k __EGL_VENDOR_LIBRARY_FILENAMES=$k/egl.json "$@" 2>&1; local rc=$?; rm -rf $t; return $rc; }
echo "START $(date +%T) resets=$R0"
echo "=== esext3 kit-f27"; withkit kit-f27 $P/bin/esext3; echo "rc=$?"
echo "=== esext3 kit-f26 (before esext3.patch)"; withkit kit-f26 $P/bin/esext3 | tail -1
echo "=== esreg kit-f27"; withkit kit-f27 $P/bin/esreg | tail -1
if [ -d $P/kit-f28 ]; then
  echo "=== srgbov kit-f28 (EXT_texture_format_sRGB_override)"; withkit kit-f28 $P/bin/srgbov; echo "rc=$?"
  echo "=== esext3 kit-f28"; withkit kit-f28 $P/bin/esext3 | tail -1
  echo "=== srgbov kit-f27 (before srgbov.patch)"; withkit kit-f27 $P/bin/srgbov | tail -2
fi
if [ -d $P/kit-f29 ]; then
  echo "=== kit-f29 (final series: no yuvplanes)"; withkit kit-f29 $P/bin/esext3 | tail -1; withkit kit-f29 $P/bin/srgbov | tail -1
  withkit kit-f29 $P/bin/esreg | tail -1; BOXT=300 withkit kit-f29 $P/bin/yuvt2 | grep -E "RESULT|FAIL"
fi
if [ -d $P/kit-f30 ]; then
  echo "=== esext4 kit-f30 (NV_explicit_attrib_location, NV_shadow_samplers_cube, NV_texture_npot_2D_mipmap, OES_compressed_ETC1_RGB8_sub_texture)"
  withkit kit-f30 $P/bin/esext4; echo "rc=$?"; echo "=== esext4 kit-f29 (before)"; withkit kit-f29 $P/bin/esext4 | tail -1
fi
R1=$(rs); [ "$R1" != "$R0" ] && echo "V3D RESET during esext3 run ($R0 -> $R1)"
echo "END $(date +%T) resets=$R1"
echo ESEXT3_DONE

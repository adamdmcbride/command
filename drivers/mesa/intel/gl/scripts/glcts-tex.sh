#!/bin/bash
# Mac (inside mac-gpu.sh): GL CTS texture-offset groups for one GL kit.  glcts-tex.sh TAG
# Results: logs/glcts-TAG.txt (one line per case: name result), logs/glcts-TAG-*.qpa
set -u
TAG=$1
. $HOME/claude-intel-gl/scripts/kit-env.sh
export HOME=$HOME/claude-intel-gl/home MESA_SHADER_CACHE_DISABLE=true EGL_PLATFORM=surfaceless  # the CTS surfaceless target calls eglGetDisplay(NULL)
cd /home/deck/claude-intel-gl/glcts
L=/home/deck/claude-intel-gl/logs; : > $L/glcts-$TAG.txt
n=0
for pat in 'KHR-GL46.gpu_shader5.texture_gather_offset*' 'KHR-GL46.ext_texture_shadow_lod.textureoffset.*' \
           'KHR-GL46.limits.*offset*' 'KHR-GL46.texture_gather.*' \
           'dEQP-GLES3.functional.shaders.texture_functions.*offset*' \
           'dEQP-GLES31.functional.texture.gather.offset*' 'KHR-GLES31.core.texture_gather.*'; do
  n=$((n+1))
  timeout 240 ./glcts --deqp-case="$pat" --deqp-surface-type=pbuffer --deqp-surface-width=${SURF:-256} --deqp-surface-height=${SURF:-256} \
    --deqp-gl-config-name=rgba8888d24s8ms0 --deqp-log-images=disable --deqp-log-shader-sources=disable \
    --deqp-log-filename=$L/glcts-$TAG-$n.qpa > $L/glcts-$TAG-$n.out 2>&1
  echo "group $n rc=$? $pat: $(grep -c '^  Pass' $L/glcts-$TAG-$n.out) pass, $(grep -cE '^  (Fail|QualityWarning|CompatibilityWarning|InternalError|Crash|Timeout)' $L/glcts-$TAG-$n.out) bad, $(grep -c '^  NotSupported' $L/glcts-$TAG-$n.out) unsupported"
  awk '/^Test case /{c=$3} /^  [A-Z][A-Za-z]+ \(/{print c, $1}' $L/glcts-$TAG-$n.out >> $L/glcts-$TAG.txt
done

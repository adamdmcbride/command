#!/bin/bash
# Pi: renders every glTF-Sample-Assets model variant (Models/*/glTF*/…) with gltfrender on the GPU, on the
# Vulkan and OpenGL backends, in queued GPU jobs of $CHUNK models each, on the driver KIT selects.
# Usage: run-gltf.sh [list file]   Results: ~/claude-khronos/logs/gltf-<KIT>/<backend>-<NN>.txt, images in img-<KIT>/
set -u
K=$HOME/claude-khronos; A=$K/src/glTF-Sample-Assets; O=$K/logs/gltf-${KIT:-next}; IMG=$K/gltf/img-${KIT:-next}
LIST=${1:-$K/gltf/models.txt}; CH=${CHUNK:-40}; mkdir -p $O $IMG
split -d -l $CH $LIST $O/part.
for be in ${BACKENDS:-vulkan opengl}; do
  for p in $O/part.*; do n=${p##*.}; f=$O/$be-$n.txt
    [ -s $f ] && [ $(grep -cE '^(PASS|FAIL)' $f) -ge $(wc -l < $p) ] && continue
    (cd $A && GPU_TIMEOUT=${GPU_TIMEOUT:-900} $K/env/gpu.sh $K/env/guard.sh gltf-${KIT:-next}-$be-$n $K/env/with-screen.sh --term "glTF $be $n" xargs -a $p $K/gltf/gltfrender -a $be -o $IMG -s 512) > $f 2> $O/$be-$n.err
    echo "$be $n pass $(grep -c ^PASS $f) fail $(grep -c ^FAIL $f) of $(wc -l < $p)"
  done
done

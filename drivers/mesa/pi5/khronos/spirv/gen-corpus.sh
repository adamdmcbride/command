#!/bin/bash
# Pi (CPU): builds the SPIR-V corpus for spvpipe from glslang's Test/ and SPIRV-Cross's shaders*/ GLSL
# sources, for every Vulkan/SPIR-V target env, plus a spirv-opt -O copy of each.
# Output: ~/claude-khronos/spirv/corpus/<env>/<name>.spv and <env>-O/<name>.spv, opengl/ (glslang -G); lists in corpus/*.list
set -u
K=$HOME/claude-khronos; T=$K/spv/inst/aarch64/spirv/bin; C=$K/spirv/corpus; rm -rf $C; mkdir -p $C
ENVS="vulkan1.0 vulkan1.1 spirv1.4 vulkan1.2 vulkan1.3 vulkan1.4"
ls $K/spv/src/glslang/Test/*.{vert,frag,comp,geom} > $C/src.txt 2>/dev/null
find $K/spv/src/SPIRV-Cross/shaders $K/spv/src/SPIRV-Cross/shaders-no-opt -type f \( -name '*.vert' -o -name '*.frag' -o -name '*.comp' -o -name '*.geom' \) ! -name '*.asm.*' >> $C/src.txt
SRC=$(cat $C/src.txt)
for e in $ENVS; do
  mkdir -p $C/$e $C/$e-O
  for f in $SRC; do
    n=$(echo "${f#$K/spv/src/}" | tr '/' '_')
    $T/glslang -V --target-env $e -o $C/$e/$n.spv "$f" >/dev/null 2>&1 || { rm -f $C/$e/$n.spv; continue; }
    $T/spirv-val --target-env $e $C/$e/$n.spv >/dev/null 2>&1 || { rm -f $C/$e/$n.spv; continue; }
    $T/spirv-opt -O --target-env=$e $C/$e/$n.spv -o $C/$e-O/$n.spv >/dev/null 2>&1 || rm -f $C/$e-O/$n.spv
  done
done
# OpenGL-flavoured SPIR-V (GL_ARB_gl_spirv), for spvgl
mkdir -p $C/opengl
for f in $SRC; do
  n=$(echo "${f#$K/spv/src/}" | tr '/' '_')
  $T/glslang -G --target-env opengl -o $C/opengl/$n.spv "$f" >/dev/null 2>&1 && $T/spirv-val --target-env opengl4.5 $C/opengl/$n.spv >/dev/null 2>&1 || rm -f $C/opengl/$n.spv
done
# SPIRV-Cross hand-written assembly (.asm.*), assembled for its declared or default env
mkdir -p $C/asm
for f in $(find $K/spv/src/SPIRV-Cross/shaders* -type f -name '*.asm.*' \( -name '*.vert' -o -name '*.frag' -o -name '*.comp' -o -name '*.geom' \)); do
  n=$(echo "${f#$K/spv/src/}" | tr '/' '_'); e=vulkan1.1; case $f in *spv14*) e=spirv1.4;; *spv16*) e=vulkan1.3;; esac
  $T/spirv-as --target-env $e -o $C/asm/$n.spv "$f" >/dev/null 2>&1 && $T/spirv-val --target-env $e $C/asm/$n.spv >/dev/null 2>&1 || rm -f $C/asm/$n.spv
done
for d in $C/*/; do b=$(basename $d); ls $d | sed "s|^|$d|" > $C/$b.list; echo "$b $(wc -l < $C/$b.list)"; done

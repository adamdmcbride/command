#!/bin/bash
# Recompile CF's hot TUs with CF's exact ARGS and profile under GCC variants; print symbol sizes.
set -u
W=/mnt/command-os/work/claude-intel-perf
P=/var/tmp/intel74/mbp/hardware/hasvk/hsw27/iris21-profile   # read-only
CF=$P/iris55cf/hswopt64
F=$W/pgofix
mkdir -p $F
[ -d $F/mesa ] || cp -a $P/iris55cf/mesa $F/mesa
if [ ! -d $F/hswopt64/src ]; then mkdir -p $F/hswopt64; cp -rs $CF/src $F/hswopt64/src; cp -rs $CF/include $F/hswopt64/include 2>/dev/null; fi
S=$F/tu; mkdir -p $S
OBJS="src/intel/isl/libisl_per_hw_ver75.a.p/isl_surface_state.c.o:isl_gfx75_buffer_fill_state_s,isl_gfx75_surf_fill_state_s
src/intel/vulkan_hasvk/libanv_hasvk_common.a.p/anv_descriptor_set.c.o:anv_descriptor_set_write_buffer,anv_descriptor_set_write_image_view,anv_UpdateDescriptorSets
src/vulkan/runtime/libvulkan_lite_runtime.a.p/vk_graphics_state.c.o:vk_dynamic_graphics_state_copy"
VARS=${VARS:-nopgo pgo ws1000 ws999}
for line in $OBJS; do
  obj=${line%%:*}; syms=${line#*:}; syms=${syms//,/ }
  read -r src args < <(python3 - $CF/cf.ninja $obj <<'PY'
import sys
L=open(sys.argv[1]).read().split("\n"); o=sys.argv[2]
for i,l in enumerate(L):
    if l.startswith("build "+o+": "):
        src=l.split(": ",1)[1].split()[1]
        for j in range(i+1,i+6):
            if L[j].startswith(" ARGS = "): print(src, L[j][8:]); break
        break
PY
)
  gcda=${obj%.o}.gcda
  gsrc=$CF/$gcda; [ -f $gsrc ] || gsrc=$P/AJ-data/$gcda
  for v in $VARS; do
    out=$S/$v/$obj; mkdir -p $(dirname $out); rm -f ${out%.o}.gcda $out
    case $v in
      nopgo) extra="";;
      pgo) extra="-fprofile-use -fprofile-partial-training -Wno-error=missing-profile";;
      ws*) extra="-fprofile-use -fprofile-partial-training -Wno-error=missing-profile --param=hot-bb-count-ws-permille=${v#ws}";;
      nodata) extra="-fprofile-use -fprofile-partial-training -Wno-error=missing-profile";;
      impl) extra="-fbranch-probabilities -fprofile-values -funroll-loops -fpeel-loops -ftracer -fvpt -finline-functions -fipa-cp -fipa-cp-clone -fipa-bit-cp -fpredictive-commoning -fsplit-loops -funswitch-loops -fgcse-after-reload -ftree-loop-vectorize -ftree-slp-vectorize -fvect-cost-model=dynamic -ftree-loop-distribute-patterns -fprofile-reorder-functions";;
      nounroll) extra="-fprofile-use -fprofile-partial-training -Wno-error=missing-profile -fno-unroll-loops -fno-peel-loops -fno-tracer";;
      *) eval "extra=\"-fprofile-use -fprofile-partial-training -Wno-error=missing-profile \$X_$v\"";;
    esac
    case $v in nopgo|nodata|impl) ;; *) cp $gsrc ${out%.o}.gcda;; esac; true || cp $gsrc ${out%.o}.gcda
    (cd $F/hswopt64 && eval "x86_64-linux-gnu-gcc $args $extra -o $out -c $src" 2> $S/$v.$(basename $obj).err) || echo "FAIL $v $obj"
    for s in $syms; do echo "$v $(bash $W/symsz.sh $out $s)"; done
    grep -h -i "mismatch\|corrupt\|not found\|changed" $S/$v.$(basename $obj).err | head -2
  done
done

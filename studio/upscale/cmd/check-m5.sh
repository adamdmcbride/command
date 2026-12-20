#!/bin/bash
# Correctness of cmd_upscale.glsl on the M5 (MoltenVK): each version without its extras must match
# the existing separate shader; with extras it must run and stay close. One verdict line.
set -uo pipefail
SDK=$HOME/VulkanSDK/1.4.363.1/macOS
export PATH=$SDK/bin:/usr/bin:/bin:/usr/sbin:/sbin VK_DRIVER_FILES=$SDK/share/vulkan/icd.d/MoltenVK_icd.json
B=$HOME/Developer/command-build; U=$B/claude-upnext/work/out; W=$B/claude-cmdup; S=$W/src; O=$W/out
rm -rf $O; mkdir -p $O; cd $S
cp $B/claude-upnext/next/shaders/command_spatial.glsl .
G="glslangValidator -V --target-env vulkan1.1 -I."
c(){ $G "$@" >/dev/null || { $G "$@"; exit 1; }; }
c -S vert fullscreen.vert -o $O/fullscreen.vert.spv
for st in frag comp; do d=; [ $st = frag ] && d=-DFRAGMENT
  c -S $st $d -DFUSED spatial.glsl -o $O/post.$st.spv
  c -S $st $d spatial.glsl -o $O/ref_bilinear.$st.spv
  c -S $st $d -DSGSR1 spatial.glsl -o $O/ref_sgsr1.$st.spv
  c -S $st $d -DFUSED -DSGSR1 spatial.glsl -o $O/ref_sgsr1_fused.$st.spv
  c -S $st $d -DCATMULL command_spatial.glsl -o $O/ref_catmull.$st.spv
  c -S $st $d -DEDGE command_spatial.glsl -o $O/ref_edge.$st.spv
  c -S $st $d cmd_upscale.glsl -o $O/cmd_bilinear.$st.spv
  c -S $st $d -DKERNEL_CATMULL cmd_upscale.glsl -o $O/cmd_catmull.$st.spv
  c -S $st $d -DKERNEL_CATMULL -DHALF cmd_upscale.glsl -o $O/cmd_catmull_half.$st.spv
  c -S $st $d -DKERNEL_EDGE cmd_upscale.glsl -o $O/cmd_edge.$st.spv
  c -S $st $d -DKERNEL_SGSR1 cmd_upscale.glsl -o $O/cmd_sgsr1.$st.spv
  c -S $st $d -DKERNEL_SGSR1 -DFUSED cmd_upscale.glsl -o $O/cmd_sgsr1_fused.$st.spv
  c -S $st $d -DSHARPEN cmd_upscale.glsl -o $O/cmd_lean.$st.spv
  c -S $st $d -DSHARPEN -DGATHER cmd_upscale.glsl -o $O/cmd_lean_gather.$st.spv
  c -S $st $d -DSHARPEN -DGATHER -DHALF cmd_upscale.glsl -o $O/cmd_tile.$st.spv
  c -S $st $d -DKERNEL_CATMULL -DSHARPEN -DFUSED cmd_upscale.glsl -o $O/cmd_bandwidth.$st.spv
done
cp $U/in720.rgba $U/nisref $O/
PU="push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3"
PP="push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3"
{
echo "reps 1"; echo "warm 1"
echo "image hdr720 1280 720 rgba16f file:in720.rgba"; echo "image glow 640 360 rgba16f noise"
echo "image post720 1280 720 rgba8 none"; echo "image out1080 1920 1080 rgba8 none"
for st in frag comp; do s=${st:0:1}; [ $st = frag ] && o=attach || o=store; k=${st:0:4}
  echo "chain post_$s"; echo "$k post.$st.spv 1280 720 sample=hdr720:lin,glow:lin $o=post720 $PP"
  for v in ref_bilinear ref_sgsr1 ref_catmull ref_edge cmd_bilinear cmd_catmull cmd_catmull_half cmd_edge cmd_sgsr1 cmd_lean cmd_lean_gather cmd_tile; do
    echo "chain ${v}_$s"; echo "$k post.$st.spv 1280 720 sample=hdr720:lin,glow:lin $o=post720 $PP"
    echo "$k $v.$st.spv 1920 1080 sample=post720:lin $o=out1080 $PU"; echo "dump out1080 c-${v}_$s.rgba"
  done
  for v in ref_sgsr1_fused cmd_sgsr1_fused cmd_bandwidth; do
    echo "chain ${v}_$s"; echo "$k $v.$st.spv 1920 1080 sample=hdr720:lin,glow:lin $o=out1080 $PU"; echo "dump out1080 c-${v}_$s.rgba"
  done
done; } > $O/cmd.spec
T=$B/gpu-turn.sh; [ -x $T ] && $T share claude-cmdup "cmd_upscale correctness pictures" >/dev/null 2>&1
U2=$B/claude-upnext/work/out/upchain_next; [ -x $U2 ] || U2=$(ls $B/claude-upnext/*/out/upchain_next 2>/dev/null | head -1)
( cd $O && $U2 cmd.spec ) > $O/run.log 2>&1; rc=$?
[ -x $T ] && $T release claude-cmdup >/dev/null 2>&1
[ $rc = 0 ] || { echo "CMDUP_CHECK FAIL run rc=$rc $(tail -3 $O/run.log | tr '\n' ' ')"; exit 1; }
cd $O; cmp1(){ ./nisref cmp "$1" "$2" 1920 1080 | sed "s|^CMP|CMP $3|"; }
for s in f c; do
  for k in bilinear catmull edge sgsr1 sgsr1_fused; do cmp1 c-cmd_${k}_$s.rgba c-ref_${k}_$s.rgba "cmd_${k}_vs_ref_$s"; done
  cmp1 c-cmd_catmull_half_$s.rgba c-ref_catmull_$s.rgba "cmd_catmull_half_vs_ref_$s"
  cmp1 c-cmd_lean_$s.rgba c-ref_bilinear_$s.rgba "cmd_lean_vs_bilinear_$s"
  cmp1 c-cmd_lean_gather_$s.rgba c-cmd_lean_$s.rgba "cmd_lean_gather_vs_lean_$s"
  cmp1 c-cmd_tile_$s.rgba c-cmd_lean_gather_$s.rgba "cmd_tile_vs_lean_gather_$s"
  cmp1 c-cmd_bandwidth_$s.rgba c-ref_catmull_$s.rgba "cmd_bandwidth_vs_catmull_$s"
  cmp1 c-ref_sgsr1_fused_$s.rgba c-ref_sgsr1_$s.rgba "fusing_itself_sgsr1_fused_vs_sgsr1_$s"
done > summary.txt
grep -E "^device" run.log | head -1 >> summary.txt
cat summary.txt
echo "CMDUP_CHECK DONE chains=$(grep -c '^CHAIN' run.log)"

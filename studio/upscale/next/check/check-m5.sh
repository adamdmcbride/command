#!/bin/bash
# Correctness check of the upscale-next ports on the M5 (MoltenVK from the Vulkan SDK), no timings:
#   check-m5.sh WORK NIS_REPO     WORK: a scratch folder; NIS_REPO: a clone of NVIDIAImageScaling
# 1. builds the shaders (build-next.sh), upchain_next and nisref;
# 2. the official NIS sample picture (samples/media/images/1080.png) made 1280 x 720 (sips), then
#    NIS's own unmodified NIS_Main.glsl (f32 and half) through nisref = the reference pictures;
# 3. the same input through every port in upchain_next (check.spec), compared with the reference;
# 4. the R-0670 scene input (in720.rgba) through next.spec once (every chain must run);
# 5. crops for looking. One verdict line: CHECK_M5 ...
# Takes a shared GPU turn (pictures, not timings).
set -uo pipefail
H=$(cd "$(dirname "$0")/.." && pwd); W=$(mkdir -p "$1" && cd "$1" && pwd); NIS=$(cd "$2" && pwd)
SDK=${VULKAN_SDK:-$HOME/VulkanSDK/1.4.363.1/macOS}
export PATH=$SDK/bin:/usr/bin:/bin:/usr/sbin:/sbin VK_DRIVER_FILES=$SDK/share/vulkan/icd.d/MoltenVK_icd.json
cd "$W"; : > check.log
say(){ echo "$*" | tee -a check.log; }
"$H/build-next.sh" out >> check.log 2>&1 || { say "CHECK_M5 FAIL build-next"; exit 1; }
CXX="clang++ -std=c++17 -O2 -I$SDK/include -L$SDK/lib -lvulkan -Wl,-rpath,$SDK/lib"
$CXX "$H/upchain_next.cpp" -o out/upchain_next >> check.log 2>&1 || { say "CHECK_M5 FAIL upchain_next build"; exit 1; }
$CXX -I"$H" "$H/check/nisref.cpp" -o out/nisref >> check.log 2>&1 || { say "CHECK_M5 FAIL nisref build"; exit 1; }
# the official shader, compiled as the VK sample's CMakeLists does (glslangValidator in place of glslc)
for v in 0 1; do
  glslangValidator -V --target-env vulkan1.1 -S comp -DNIS_SCALER=1 -DNIS_BLOCK_WIDTH=32 -DNIS_BLOCK_HEIGHT=24 -DNIS_THREAD_GROUP_SIZE=256 \
    -DNIS_USE_HALF_PRECISION=$v -DNIS_GLSL=1 "$H/shaders/nis/NIS_Main.glsl" -o out/official_h$v.spv >> check.log 2>&1 || { say "CHECK_M5 FAIL official compile h$v"; exit 1; }
done
cmp -s "$H/shaders/nis/NIS_Scaler.h" "$NIS/NIS/NIS_Scaler.h" && cmp -s "$H/shaders/nis/NIS_Main.glsl" "$NIS/NIS/NIS_Main.glsl" || { say "CHECK_M5 FAIL vendored NIS differs from $NIS"; exit 1; }
# inputs
sips -z 720 1280 "$NIS/samples/media/images/1080.png" --out sample720.png >> check.log 2>&1
python3 -I "$H/check/rgba_png.py" toraw sample720.png out/sample720.rgba >> check.log
python3 -I "$H/check/rgba_png.py" toraw "$NIS/samples/media/images/1080.png" out/sample1080.rgba >> check.log
cp "${IN720:-$W/../inputs/in720.rgba}" out/in720.rgba || { say "CHECK_M5 FAIL no in720.rgba"; exit 1; }
P=$(sed 's/^push=//' out/nis_push.txt)
cat > out/check.spec <<EOF
# NIS / Catmull-Rom / edge on the official NIS sample picture (1280x720 by sips) -> 1920x1080
reps 1
warm 1
image src 1280 720 rgba8 raw:sample720.rgba
image coef_s 2 64 rgba16f raw:nis_coef_scaler.rgba16f
image coef_u 2 64 rgba16f raw:nis_coef_usm.rgba16f
image out1080 1920 1080 rgba8 none
chain nis_cs
comp nis_cs.spv 1920 1080 sample=src:lin,coef_s:near,coef_u:near store=out1080 push=$P groups=60,45 needs=shared:21776
dump out1080 c-nis_cs.rgba
chain nis_cs16
comp nis_cs16.spv 1920 1080 sample=src:lin,coef_s:near,coef_u:near store=out1080 push=$P groups=60,68 needs=shared:16208
dump out1080 c-nis_cs16.rgba
chain nis_cs_half
comp nis_cs_half.spv 1920 1080 sample=src:lin,coef_s:near,coef_u:near store=out1080 push=$P groups=60,45
dump out1080 c-nis_cs_half.rgba
chain nis_px_f
frag nis_px.frag.spv 1920 1080 sample=src:lin,coef_s:near,coef_u:near attach=out1080 push=$P
dump out1080 c-nis_px_f.rgba
chain nis_px_gather_f
frag nis_px_gather.frag.spv 1920 1080 sample=src:lin,coef_s:near,coef_u:near attach=out1080 push=$P
dump out1080 c-nis_px_gather_f.rgba
chain nis_px_c
comp nis_px.comp.spv 1920 1080 sample=src:lin,coef_s:near,coef_u:near store=out1080 push=$P
dump out1080 c-nis_px_c.rgba
EOF
for k in bilinear catmull edge; do for st in frag comp; do
  if [ $st = frag ]; then o=attach; else o=store; fi
  printf "chain %s_%s\n%s %s.%s.spv 1920 1080 sample=src:lin %s=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3\ndump out1080 c-%s_%s.rgba\n" \
    $k ${st:0:1} ${st:0:4} $k $st $o $k ${st:0:1} >> out/check.spec
done; done
sed "s|@NIS_PUSH@|$P|" "$H/next.spec.in" > out/next.spec
T=$HOME/Developer/command-build/gpu-turn.sh
[ -x "$T" ] && $T share claude-upnext "upscale-next correctness pictures" >> check.log 2>&1
( cd out
  ./nisref official_h0.spv sample720.rgba 1280 720 1920 1080 0.5 ref_h0.rgba
  ./nisref official_h1.spv sample720.rgba 1280 720 1920 1080 0.5 ref_h1.rgba
  ./upchain_next check.spec
  ./upchain_next next.spec ) > out/run.log 2>&1; rc=$?
[ -x "$T" ] && $T release claude-upnext >> check.log 2>&1
cat out/run.log >> check.log
[ $rc = 0 ] || { say "CHECK_M5 FAIL run rc=$rc: $(grep -iE 'fail|error|no ' out/run.log | head -3 | tr '\n' ' ')"; exit 1; }
cd out
c(){ ./nisref cmp "$1" "$2" 1920 1080 | sed "s|^CMP|CMP $3|"; }
{
  grep -E '^(device|caps)' run.log | sort -u
  c ref_h0.rgba ref_h1.rgba "official_f32_vs_official_half"
  for v in nis_cs nis_cs16 nis_px_f nis_px_gather_f nis_px_c; do c c-$v.rgba ref_h0.rgba "${v}_vs_official_f32"; done
  c c-nis_cs_half.rgba ref_h1.rgba "nis_cs_half_vs_official_half"
  for k in catmull edge bilinear; do c c-${k}_f.rgba c-${k}_c.rgba "${k}_frag_vs_comp"; done
  for v in ref_h0 c-nis_px_f c-catmull_f c-edge_f c-bilinear_f; do c $v.rgba sample1080.rgba "${v#c-}_vs_original1080"; done
  grep -E '^CHAIN' run.log
} | tee -a ../check.log > ../summary.txt
for v in ref_h0 c-nis_px_f c-nis_cs c-catmull_f c-edge_f c-bilinear_f; do
  python3 -I "$H/check/rgba_png.py" crop $v.rgba 1920 1080 880 400 240 160 3 ../crop-${v#c-}.png
done
python3 -I "$H/check/rgba_png.py" topng pic-nis_f.rgba 1920 1080 ../scene-nis_f.png
python3 -I "$H/check/rgba_png.py" topng pic-catmull_f.rgba 1920 1080 ../scene-catmull_f.png
python3 -I "$H/check/rgba_png.py" topng pic-edge_f.rgba 1920 1080 ../scene-edge_f.png
cd ..
m=$(grep -E '_vs_official' summary.txt | grep -v '^CMP official_' | sed -E 's/.*max=([0-9]+).*/\1/' | sort -n | tail -1)
ch=$(grep -c '^CHAIN' out/run.log)
say "CHECK_M5 DONE chains=$ch worst_port_vs_official_max=$m (8-bit steps) summary=$W/summary.txt"

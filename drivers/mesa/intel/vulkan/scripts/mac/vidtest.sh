#!/bin/bash
# vidtest.sh VDIR [clip...] : Vulkan Video H.264 decode on HasVK, framemd5 vs software.
# Runs inside gpurun.sh (lock, timeout, temperature guard). Writes VDIR/vid-<clip>.md5/.log.
cd ~/claude-intel-vk; . bin/env.sh
V=$1; shift
export VK_DRIVER_FILES=$PWD/$V/icd.json
C=$PWD/vidclips
clips=${*:-$(cd $C; ls *.264)}
for f in $clips; do
  b=${f%.264}
  timeout 120 ffmpeg -hide_banner -nostdin -y -init_hw_device vulkan=vk:0 -filter_hw_device vk \
     -hwaccel vulkan -hwaccel_device vk -hwaccel_output_format vulkan -i $C/$f \
     -vf hwdownload,format=nv12 -f framemd5 $V/vid-$b.md5 > $V/vid-$b.log 2>&1
  rc=$?
  n=$(grep -vc "^#" $C/$b.sw.md5)
  m=$(diff <(grep -v "^#" $C/$b.sw.md5 | awk -F, "{print \$6}") <(grep -v "^#" $V/vid-$b.md5 2>/dev/null | awk -F, "{print \$6}") | grep -c "^>")
  ok=$(paste -d" " <(grep -v "^#" $C/$b.sw.md5 | awk -F, "{print \$6}") <(grep -v "^#" $V/vid-$b.md5 2>/dev/null | awk -F, "{print \$6}") | awk "\$1==\$2{c++} END{print c+0}")
  echo "VIDTEST $b rc=$rc frames_match=$ok/$n"
  if grep -qi "DEVICE_LOST\|device lost\|GPU hang" $V/vid-$b.log; then echo "VIDTEST stop: device lost on $b"; break; fi
done

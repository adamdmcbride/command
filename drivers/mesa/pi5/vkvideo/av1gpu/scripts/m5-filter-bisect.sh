# M5 guest: av1gpu (lavapipe) vs dav1d with each in-loop filter set, grain off.
#   m5-filter-bisect.sh clip W H BITS
G=/mnt/command-os/work/claude-vkvideo/av1gpu; c=$1; W=$2; H=$3; B=$4
D="env LD_LIBRARY_PATH=$G/dav1d/root/usr/lib/aarch64-linux-gnu $G/dav1d/root/usr/bin/dav1d"
L="env LD_LIBRARY_PATH=$G/lvp/root/usr/lib/aarch64-linux-gnu VK_DRIVER_FILES=$G/lvp/lvp.json HOME=$G/home"
for m in "lf,cdef,lr,fg none" "lf,fg nodeblock" "cdef,fg nocdef" "lr,fg norestoration" "fg all"; do
  set -- $m
  $D -q -i $G/t/clips/$c.ivf --inloopfilters $2 --filmgrain 0 --muxer yuv -o - 2>/dev/null | $G/build/av1gpu --md5-yuv $W $H $B - > /tmp/r.md5
  AV1GPU_SKIP=$1 $L timeout -k 10 600 $G/build/av1gpu --spv $G/t/spv --md5 $G/t/clips/$c.ivf 2>/dev/null | grep ^frame > /tmp/o.md5
  echo "$c filters=$2: $(paste -d' ' /tmp/o.md5 /tmp/r.md5 | awk '{printf "%s", ($3==$6?".":"X")}')"
done

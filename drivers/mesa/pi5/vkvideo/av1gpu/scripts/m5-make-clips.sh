# M5 guest: makes the libaom test clips (film grain, superres, 128x128 superblocks
# with tiles) from decoded sources and their dav1d per-frame MD5s.
G=/mnt/command-os/work/claude-vkvideo/av1gpu; C=$G/t/clips; R=$G/t/ref
E="env LD_LIBRARY_PATH=$G/aom/root/usr/lib/aarch64-linux-gnu $G/aom/root/usr/bin/aomenc"
D="env LD_LIBRARY_PATH=$G/dav1d/root/usr/lib/aarch64-linux-gnu $G/dav1d/root/usr/bin/dav1d"
cd /tmp
$D -q -i $C/t480.ivf -o /tmp/src480.y4m 2>/dev/null
$D -q -i $C/t144p10.ivf -o /tmp/src144p10.y4m 2>/dev/null
COMMON="--limit=6 --cpu-used=6 --end-usage=q --cq-level=40 --threads=4 -q"
$E $COMMON --film-grain-test=1 -o $C/fg1.ivf /tmp/src480.y4m
$E $COMMON --film-grain-test=10 -o $C/fg10.ivf /tmp/src480.y4m
$E $COMMON --film-grain-test=1 --bit-depth=10 --input-bit-depth=10 -o $C/fg1p10.ivf /tmp/src144p10.y4m
$E $COMMON --superres-mode=1 --superres-denominator=12 --superres-kf-denominator=14 -o $C/sr.ivf /tmp/src480.y4m
$E $COMMON --superres-mode=1 --superres-denominator=12 --bit-depth=10 --input-bit-depth=10 -o $C/srp10.ivf /tmp/src144p10.y4m
for c in fg1:854:480:8 fg10:854:480:8 fg1p10:176:144:10 sr:854:480:8 srp10:176:144:10; do
  IFS=: read n w h b <<< "$c"
  $D -q -i $C/$n.ivf --muxer yuv -o - 2>/dev/null | $G/build/av1gpu --md5-yuv $w $h $b - > $R/$n.md5
  $D -q -i $C/$n.ivf --filmgrain 0 --muxer yuv -o - 2>/dev/null | $G/build/av1gpu --md5-yuv $w $h $b - > $R/$n-nofg.md5
  echo "$n $(ls -l $C/$n.ivf | awk '{print $5}') bytes, $(wc -l < $R/$n.md5) frames"
done
rm -f /tmp/src144p10.y4m
$D -q -i $C/av1m10-1080.ivf --limit 8 -o /tmp/src1080p10.y4m 2>/dev/null
COMMON="--limit=8 --cpu-used=6 --end-usage=q --cq-level=30 --threads=4 -q --sb-size=128"
$E $COMMON --tile-columns=1 --tile-rows=1 -o $C/sb128.ivf /tmp/src480.y4m
$E $COMMON --tile-columns=2 --bit-depth=10 --input-bit-depth=10 -o $C/sb128p10.ivf /tmp/src1080p10.y4m
for c in sb128:854:480:8 sb128p10:1920:1080:10; do
  IFS=: read n w h b <<< "$c"
  $D -q -i $C/$n.ivf --muxer yuv -o - 2>/dev/null | $G/build/av1gpu --md5-yuv $w $h $b - > $R/$n.md5
  echo "$n $(ls -l $C/$n.ivf | awk '{print $5}') bytes, $(wc -l < $R/$n.md5) frames"
done
rm -f /tmp/src480.y4m /tmp/src1080p10.y4m

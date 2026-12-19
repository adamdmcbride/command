# M5 guest: compares av1gpu (lavapipe) per frame with t/ref/<clip>[-suffix].md5.
#   m5-frames.sh clip [AV1GPU_SKIP list] [ref suffix]   (env FR=frames, TMO=seconds)
G=/mnt/command-os/work/claude-vkvideo/av1gpu; c=$1; sk=${2:-x}; rs=${3:+-$3}
AV1GPU_SKIP=$sk LD_LIBRARY_PATH=$G/lvp/root/usr/lib/aarch64-linux-gnu VK_DRIVER_FILES=$G/lvp/lvp.json HOME=$G/home timeout -k 10 ${TMO:-300} $G/build/av1gpu --spv $G/t/spv --md5 ${FR:+--frames $FR} $G/t/clips/$c.ivf 2>/dev/null | grep ^frame > /tmp/o-$c.md5
echo "$c skip=$sk: $(paste -d' ' /tmp/o-$c.md5 $G/t/ref/$c$rs.md5 | awk 'NF==6{n++; b+=($3!=$6)} END{printf "%d frames, %d differ", n, b}')"

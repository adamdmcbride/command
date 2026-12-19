#!/bin/bash
# Pi (caller holds the GPU lock): the 600-frame 4K Main10 ffmpeg CLI CMA check, then kit-va5's C++ 10-bit CPU
# detile time (vagetimg cpu) and in-place TFU on kit-va7. No gate (coordinator, after the KDE restart): CmaFree reads
# low while movable page cache sits in CMA, which the kernel migrates out on demand. CmaFree, MemAvailable and the
# debugfs dma-buf count/size are logged before and after.
P=$HOME/claude-standards; O=$P/va-out; c(){ awk "/CmaFree/{print \$2}" /proc/meminfo; }
st(){ echo "STATE $1 CmaFree_kb=$(c) CmaTotal_kb=$(awk "/CmaTotal/{print \$2}" /proc/meminfo) MemAvailable_kb=$(awk "/MemAvailable/{print \$2}" /proc/meminfo) $(awk '/^[0-9]/{n++; s+=$1; if($5=="drm")d++} END{printf "dmabufs=%d dmabuf_mib=%.1f drm_exported=%d", n, s/1048576, d}' /sys/kernel/debug/dma_buf/bufinfo 2>/dev/null)"; }
st start
K=$P/kit-va5; V="HOME=$P/home LIBVA_V4L2_TRACE=1 LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K"
( m=$(c); while [ ! -e $O/cma.stop ]; do v=$(c); [ $v -lt $m ] && m=$v; echo $m > $O/cma.min; sleep 0.2; done ) &
rm -f $O/cma.stop; t0=$(date +%s.%N)
env $V timeout 300 ffmpeg -nostdin -hide_banner -loglevel error -stream_loop 4 -hwaccel vaapi -hwaccel_device /dev/dri/renderD128 \
  -hwaccel_output_format vaapi -i $O/test-3840x2160-main10-60-120.mkv -frames:v 600 -vf "hwdownload,format=p010le" -f null - 2> $O/cma.err
rc=$?; t1=$(date +%s.%N); touch $O/cma.stop; sleep 0.5
echo "=== ffmpeg 600 frames kit-va5 (tfu in place) rc=$rc seconds=$(echo "$t1 - $t0" | bc) capture_buffers_allocated=$(grep -c "allocated CAPTURE buffer" $O/cma.err) CmaFree_min_kb=$(cat $O/cma.min) CmaFree_end_kb=$(c) $(grep -m1 "failed to allocate" $O/cma.err)"
rm -f $O/cma.err $O/cma.min $O/cma.stop; st after-ffmpeg
for r in "kit-va5 cpu V4L2R_SAND_CPU=1" "kit-va5 tfu" "kit-va7 tfu"; do set -- $r; K=$P/$1
  echo "--- vagetimg $1 $2 4K Main10 CmaFree_kb=$(c)"
  env $3 HOME=$P/home LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K timeout 300 \
    $P/bin/vagetimg $O/test-3840x2160-main10-60-120.mkv 60 2>&1 | grep "^GETIMAGE\|^RESULT\|failed to allocate" | head -3; done
st end
echo CMA600_DONE

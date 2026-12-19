#!/bin/bash
# Pi (caller holds the GPU lock): vaGetImage timed directly (vagetimg, 2 extra surfaces), three driver modes, bit-exact
# against software; how many CAPTURE buffers each client makes the driver allocate (LIBVA_V4L2_TRACE).
P=$HOME/claude-standards; O=$P/va-out; K=$P/${KIT:-kit-va4}
run(){ local mode=$1 clip=$2 n=$3; local E=; [ $mode = cpu ] && E=V4L2R_SAND_CPU=1; [ $mode = copy ] && E=V4L2R_TFU_COPY=1
  echo "--- $mode $clip CMA_FREE_KB $(awk "/CmaFree/{print \$2}" /proc/meminfo)"
  env $E HOME=$P/home LIBVA_V4L2_TRACE=1 LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K timeout 240 $P/bin/vagetimg $O/$clip $n > $O/gi.out 2> $O/gi.err
  grep "^IMAGE\|^GETIMAGE\|^RESULT" $O/gi.out; grep -v "^libva-v4l2request: \(bind\|release\|allocated\|decod\|using\|detected\)" $O/gi.err | grep -i "fail\|error\|refused" | head -3
  echo "capture_buffers_allocated=$(grep -c "allocated CAPTURE buffer" $O/gi.err)"; }
for m in tfu copy cpu; do run $m test-3840x2160-main10-60-120.mkv 60; done
rm -f $O/gi.out $O/gi.err
for m in tfu cpu; do run $m test-3840x2160-main-60-120.mkv 60; done; rm -f $O/gi.out $O/gi.err
# CMA check (coordinator): CmaFree before, ffmpeg CLI 4K Main10 hwdownload for 600 frames, CmaFree minimum while it runs.
c(){ awk "/CmaFree/{print \$2}" /proc/meminfo; }
echo "=== CMA ffmpeg CLI 600 frames: CmaFree_start_kb=$(c) CmaTotal_kb=$(awk "/CmaTotal/{print \$2}" /proc/meminfo)"
echo "dma_buf bufinfo readable: $([ -r /sys/kernel/debug/dma_buf/bufinfo ] && echo yes || echo no)"
echo "my processes holding dmabufs:"; for p in $(pgrep -u $(id -u)); do n=$(grep -l "^exp_name" /proc/$p/fdinfo/* 2>/dev/null | wc -l); [ $n -gt 0 ] && echo "  pid $p $(cat /proc/$p/comm) dmabufs=$n sizes_mb=$(grep -h "^size:" $(grep -l "^exp_name" /proc/$p/fdinfo/* 2>/dev/null) | awk "{s+=\$2} END{printf \"%.0f\", s/1048576}")"; done
( m=$(c); while kill -0 $$ 2>/dev/null && [ ! -e $O/cma.stop ]; do v=$(c); [ $v -lt $m ] && m=$v; echo $m > $O/cma.min; sleep 0.2; done ) &
rm -f $O/cma.stop
env HOME=$P/home LIBVA_V4L2_TRACE=1 LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K timeout 240 ffmpeg -nostdin -hide_banner -loglevel error \
  -stream_loop 4 -hwaccel vaapi -hwaccel_device /dev/dri/renderD128 -hwaccel_output_format vaapi -i $O/test-3840x2160-main10-60-120.mkv -frames:v 600 -vf "hwdownload,format=p010le" -f null - 2> $O/gi.err
rc=$?; touch $O/cma.stop; sleep 0.5
echo "rc=$rc capture_buffers_allocated=$(grep -c "allocated CAPTURE buffer" $O/gi.err) CmaFree_min_kb=$(cat $O/cma.min) CmaFree_end_kb=$(c) $(grep -m1 "failed to allocate" $O/gi.err)"
rm -f $O/gi.err $O/cma.min $O/cma.stop
# Write fences (kit-va6): a new fence per re-decode, and nothing else changes (GetImage bit-exact, kwin playback fps).
for k in kit-va5 kit-va6; do echo "=== vafence $k"
  env HOME=$P/home LIBVA_DRIVERS_PATH=$P/$k/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$P/$k timeout 120 $P/bin/vafence $O/test-1920x1080-main-60-120.mkv 30 2>/dev/null | grep "^FRAME 2[0-9]\|^SUMMARY\|^RESULT"; done
KIT=kit-va6; K=$P/kit-va6; run tfu test-3840x2160-main10-60-120.mkv 60
echo "=== vaplane2 kit-va6 4K NV12 through kwin"
timeout 60 env WAYLAND_DISPLAY=/run/command-kde/kde02 HOME=$P/home LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K \
  $P/bin/vaplane2 $O/test-3840x2160-main-60-120.mkv 420 2>&1 | grep "^GPU\|^RESULT"
rm -f $O/gi.out $O/gi.err

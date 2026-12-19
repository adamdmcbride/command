#!/bin/bash
# Pi (caller holds the GPU lock): vaGetImage timed directly (vagetimg, 2 extra surfaces), three driver modes, bit-exact
# against software; how many CAPTURE buffers each client makes the driver allocate (LIBVA_V4L2_TRACE).
P=$HOME/claude-standards; O=$P/va-out; K=$P/kit-va4
run(){ local mode=$1 clip=$2 n=$3; local E=; [ $mode = cpu ] && E=V4L2R_SAND_CPU=1; [ $mode = copy ] && E=V4L2R_TFU_COPY=1
  echo "--- $mode $clip CMA_FREE_KB $(awk "/CmaFree/{print \$2}" /proc/meminfo)"
  env $E HOME=$P/home LIBVA_V4L2_TRACE=1 LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K timeout 240 $P/bin/vagetimg $O/$clip $n > $O/gi.out 2> $O/gi.err
  grep "^IMAGE\|^GETIMAGE\|^RESULT" $O/gi.out; grep -v "^libva-v4l2request: \(bind\|release\|allocated\|decod\|using\|detected\)" $O/gi.err | grep -i "fail\|error\|refused" | head -3
  echo "capture_buffers_allocated=$(grep -c "allocated CAPTURE buffer" $O/gi.err)"; }
for m in tfu copy cpu; do run $m test-3840x2160-main10-60-120.mkv 60; done
for m in tfu copy cpu; do run $m test-3840x2160-main-60-120.mkv 60; done
run tfu test-1920x1080-main-60-120.mkv 60
echo "--- ffmpeg CLI 4K main10 hwdownload, 30 frames: CAPTURE buffers"
env HOME=$P/home LIBVA_V4L2_TRACE=1 LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K timeout 60 ffmpeg -nostdin -hide_banner -loglevel error \
  -hwaccel vaapi -hwaccel_device /dev/dri/renderD128 -hwaccel_output_format vaapi -i $O/test-3840x2160-main10-60-120.mkv -frames:v 30 -vf "hwdownload,format=p010le" -f null - 2> $O/gi.err
echo "rc=$? capture_buffers_allocated=$(grep -c "allocated CAPTURE buffer" $O/gi.err) $(grep -m1 "failed to allocate" $O/gi.err)"
rm -f $O/gi.out $O/gi.err

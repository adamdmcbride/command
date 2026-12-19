#!/bin/bash
# kwin-trace.sh on|off|dump FILE : uprobes on KWin 6.6.2's direct-scanout decisions (offsets of /usr/lib/libkwin.so.6, r26).
T=/sys/kernel/tracing; L=/usr/lib/libkwin.so.6; S="sudo -n"
case $1 in
on)
  $S sh -c "echo > $T/trace; cat >> $T/uprobe_events" <<P
p:kw/cand $L:0x227f80 item=%x1
r:kw/shadow $L:0x541f48 ret=\$retval:u8
r:kw/effects $L:0x29968c ret=\$retval:u8
r:kw/modeset $L:0x530540 ret=\$retval:u8
r:kw/noplanes $L:0x53ade4 ret=\$retval:u8
p:kw/import $L:0x530fb0
p:kw/scene $L:0x3db4e8 max=%x1
r:kw/prime /usr/lib/libdrm.so.2:0xbba0 ret=\$retval:s32
r:kw/addfb /usr/lib/libdrm.so.2:0xee28 ret=\$retval:s32
r:kw/commit /usr/lib/libdrm.so.2:0x112a0 ret=\$retval:s32
p:kw/commitflags /usr/lib/libdrm.so.2:0x112a0 flags=%x2:x32
r:kw/addfb2 /usr/lib/libdrm.so.2:0xef20 ret=\$retval:s32
P
  $S sh -c "cat >> $T/kprobe_events" <<P
r:kk/atomic drm_mode_atomic_ioctl ret=\$retval:s32
r:kk/addfb2k drm_mode_addfb2_ioctl ret=\$retval:s32
r:kk/flip drm_mode_page_flip_ioctl ret=\$retval:s32
r:kk/checkonly drm_atomic_check_only ret=\$retval:s32
r:kk/planecheck vc4_plane_atomic_check ret=\$retval:s32
r:kk/helpercheck drm_atomic_helper_check_plane_state ret=\$retval:s32
r:kk/modeset6 vc6_plane_mode_set ret=\$retval:s32
P
  $S sh -c "echo 1 > $T/options/record-tgid; echo 1 > $T/events/kw/enable; echo 1 > $T/events/kk/enable" ;;
off)
  $S sh -c "echo 0 > $T/events/kk/enable; for e in atomic addfb2k flip checkonly planecheck helpercheck modeset6; do echo -:kk/\$e >> $T/kprobe_events; done"
  $S sh -c "echo 0 > $T/events/kw/enable; echo '-:kw/cand' >> $T/uprobe_events; for e in shadow effects modeset noplanes import scene prime addfb commit commitflags addfb2; do echo \"-:kw/\$e\" >> $T/uprobe_events; done" ;;
dump)
  K=$(pgrep -x kwin_wayland | while read p; do grep -q -- --drm /proc/$p/cmdline && echo $p; done | head -1)
  $S cat $T/trace | grep -E -- "\( *$K\)" | grep -oE "(cand|shadow|effects|modeset|noplanes|import|scene|prime|addfb2|addfb|commit|commitflags|atomic|addfb2k|flip|checkonly|planecheck|helpercheck|modeset6): \([^)]*\)( [a-z]+=[-0-9a-fx]+)?" | sed 's/: ([^)]*)//' | sort | uniq -c > $2 ;;
esac

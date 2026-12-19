#!/bin/bash
# gdgl6: is glInvalidateFramebuffer (GL 4.3, called unloaded on the GL 4.0 context) the only
# desktop-GL blocker? Private kwin_wayland --virtual + Xwayland :94 (the KDE session is down).
# (1) g79 kit (GL 4.6) plain; (2) g79 under gdb + glibc malloc_debug MALLOC_CHECK_=3;
# (3) system Mesa with MESA_GL_VERSION_OVERRIDE=4.3 (diagnostic only). 150 s each.
# Run under: flock ~/claude-gpu.lock command-fan-max -- env -u LD_PRELOAD ./gdgl6.sh   (no fan writes)
cd ~/claude-gl46; O=$PWD/gdgl6; rm -rf $O; mkdir -p $O/rt $O/home; chmod 700 $O/rt
echo "[start] $(date +%T) $(command-fan-max status)" > $O/fan.txt
SRC=/run/command-carrier/home/john/command-build/src
B=$SRC/godot/bin; mountpoint -q $B || { sudo -n mount --bind ~/claude-pi/gdbin $B && trap "sudo -n umount $B" EXIT; }
E="LD_LIBRARY_PATH=$PWD/gfbo-env/g79lib LIBGL_DRIVERS_PATH=$PWD/gfbo-env/dri"
cat > $O/session.sh <<IN
#!/bin/bash
Xwayland :94 -noreset -nolisten tcp > $O/xwayland.log 2>&1 & xw=\$!
for i in \$(seq 100); do [ -S /tmp/.X11-unix/X94 ] && break; sleep 0.1; done
G=$HOME/claude-pi/bin/godot-clock3
run() { local n=\$1 t=\$2 to=\$3; shift 3; local ev=(); while [ "\$1" != -- ]; do ev+=("\$1"); shift; done; shift
  mkdir -p $O/\$n/home
  (cd $SRC && env -u WAYLAND_DISPLAY -u LD_LIBRARY_PATH -u __EGL_VENDOR_LIBRARY_FILENAMES DISPLAY=:94 HOME=$O/\$n/home \
     GODOT_COMMAND_QUALITY=pi4 GODOT_BAR_QUALITY=pi4 COMMAND_GL_SAY=1 PI_ADD=pi_add.gd PI_DO=nosel __GLX_VENDOR_LIBRARY_NAME=mesa \
     MESA_SHADER_CACHE_DISABLE=true "\${ev[@]}" timeout --foreground \$to "\$@" \$G --display-driver x11 --audio-driver Dummy \
     --rendering-method gl_compatibility --rendering-driver opengl3 --render-thread \$t --resolution 1280x720 --path godot \
     --script res://sim_native/pi_bench4.gd -- --client deck --battle 60 --distance 6000 --warmup 60 --frames 120 --size 1280x720) \
     > $O/\$n/game.log 2>&1 < /dev/null
  echo "\$n rc=\$? \$(date +%T) \$(command-fan-max status)" >> $O/fan.txt; }
GDB=(gdb -q -batch -ex "set pagination off" -ex "set environment LD_PRELOAD=/usr/lib/libc_malloc_debug.so.0" \
     -ex "set environment MALLOC_CHECK_=3" -ex "handle SIGPIPE nostop noprint" -ex run -ex bt -ex "info threads" \
     -ex "thread apply all bt 12" --args)
run g79-plain separate 150 $E --
run g79-md safe 150 $E -- "\${GDB[@]}"
run sys-gl43 separate 150 MESA_GL_VERSION_OVERRIDE=4.3 --
kill \$xw 2>/dev/null
IN
chmod 700 $O/session.sh
env -u DISPLAY -u WAYLAND_DISPLAY HOME=$O/home XDG_RUNTIME_DIR=$O/rt timeout 600 dbus-run-session kwin_wayland --virtual \
  --width 1920 --height 1080 --socket claude-gl46-gd --exit-with-session $O/session.sh > $O/kwin.log 2>&1
echo "kwin rc=$? [end] $(date +%T) $(command-fan-max status)" >> $O/fan.txt
echo done > $O/done

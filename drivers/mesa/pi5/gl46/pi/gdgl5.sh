#!/bin/bash
# Godot desktop GL (system Mesa) inside a private kwin_wayland --virtual + Xwayland :94 (the KDE
# session is down): (1) plain, 120 s, does the crash reproduce; (2)/(3) gdb + glibc malloc_debug
# MALLOC_CHECK_=3, safe and separate thread, 240 s each: the first corrupt chunk aborts with a stack.
# Run under: flock ~/claude-gpu.lock command-fan-max -- env -u LD_PRELOAD ./gdgl5.sh   (no fan writes)
cd ~/claude-gl46; O=$PWD/gdgl5; rm -rf $O; mkdir -p $O/rt $O/home; chmod 700 $O/rt
echo "[start] $(command-fan-max status)" > $O/fan.txt
SRC=/run/command-carrier/home/john/command-build/src
B=$SRC/godot/bin; mountpoint -q $B || { sudo -n mount --bind ~/claude-pi/gdbin $B && trap "sudo -n umount $B" EXIT; }
cat > $O/session.sh <<IN
#!/bin/bash
Xwayland :94 -noreset -nolisten tcp > $O/xwayland.log 2>&1 & xw=\$!
for i in \$(seq 100); do [ -S /tmp/.X11-unix/X94 ] && break; sleep 0.1; done
G=$HOME/claude-pi/bin/godot-clock3
run() { local n=\$1 t=\$2 to=\$3; shift 3; mkdir -p $O/\$n/home
  (cd $SRC && env -u WAYLAND_DISPLAY -u LD_LIBRARY_PATH -u __EGL_VENDOR_LIBRARY_FILENAMES DISPLAY=:94 HOME=$O/\$n/home \
     GODOT_COMMAND_QUALITY=pi4 GODOT_BAR_QUALITY=pi4 COMMAND_GL_SAY=1 PI_ADD=pi_add.gd PI_DO=nosel __GLX_VENDOR_LIBRARY_NAME=mesa \
     MESA_SHADER_CACHE_DISABLE=true timeout --foreground \$to "\$@" \$G --display-driver x11 --audio-driver Dummy \
     --rendering-method gl_compatibility --rendering-driver opengl3 --render-thread \$t --resolution 1280x720 --path godot \
     --script res://sim_native/pi_bench4.gd -- --client deck --battle 60 --distance 6000 --warmup 60 --frames 120 --size 1280x720) \
     > $O/\$n/game.log 2>&1 < /dev/null
  echo "\$n rc=\$? \$(command-fan-max status)" >> $O/fan.txt; }
GDB=(gdb -q -batch -ex "set pagination off" -ex "set environment LD_PRELOAD=/usr/lib/libc_malloc_debug.so.0" \
     -ex "set environment MALLOC_CHECK_=3" -ex "handle SIGPIPE nostop noprint" -ex run -ex bt -ex "info threads" \
     -ex "thread apply all bt 12" --args)
run plain-separate separate 120
run md-gl-safe safe 240 "\${GDB[@]}"
run md-gl-separate separate 240 "\${GDB[@]}"
kill \$xw 2>/dev/null
IN
chmod 700 $O/session.sh
env -u DISPLAY -u WAYLAND_DISPLAY HOME=$O/home XDG_RUNTIME_DIR=$O/rt timeout 700 dbus-run-session kwin_wayland --virtual \
  --width 1920 --height 1080 --socket claude-gl46-gd --exit-with-session $O/session.sh > $O/kwin.log 2>&1
echo "kwin rc=$? [end] $(command-fan-max status)" >> $O/fan.txt
echo done > $O/done

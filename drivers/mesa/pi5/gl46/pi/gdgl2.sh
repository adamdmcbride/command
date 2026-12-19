#!/bin/bash
# Godot (the perf lane's godot-clock3, run-desktops.sh's game arguments) on desktop GL under KDE's X
# server under gdb (backtrace of the desktop-GL crash), with an ES run of the same command first; MESA_DEBUG=1 for Mesa's GL error lines: system Mesa (separate and safe render
# thread), then my g79 kit (system GLX loader and DRI shim, g79 libgallium; gfbo.sh made the dirs).
cd ~/claude-gl46; O=$PWD/gdgl2; rm -rf $O; mkdir -p $O
echo "[start] $(command-fan-max status)" > $O/fan.txt
SRC=/run/command-carrier/home/john/command-build/src; G=$HOME/claude-pi/bin/godot-clock3
x=$(pgrep -x plasmashell | head -1); d=$(sudo -n cat /proc/$x/environ | tr '\0' '\n' | sed -n 's/^DISPLAY=//p')
B=$SRC/godot/bin; mountpoint -q $B || { sudo -n mount --bind ~/claude-pi/gdbin $B && trap "sudo -n umount $B" EXIT; }
run() { # name thread driver gdb(0/1) [env...]
  local n=$1 t=$2 r=$3 g=$4; shift 4; local dbg=(); [[ $g == 1 ]] && dbg=(gdb -q -batch -ex run -ex "thread apply all bt 25" -ex "info registers pc" --args); mkdir -p $O/$n/home
  (cd $SRC && env -u WAYLAND_DISPLAY -u LD_LIBRARY_PATH -u LIBGL_DRIVERS_PATH -u __EGL_VENDOR_LIBRARY_FILENAMES \
     XDG_RUNTIME_DIR=/run/command-kde DISPLAY=${d:-:0} HOME=$O/$n/home GODOT_COMMAND_QUALITY=pi4 GODOT_BAR_QUALITY=pi4 \
     COMMAND_GL_SAY=1 PI_ADD=pi_add.gd PI_DO=nosel __GLX_VENDOR_LIBRARY_NAME=mesa MESA_DEBUG=1 MESA_SHADER_CACHE_DISABLE=true "$@" \
     timeout --foreground 120 "${dbg[@]}" $G --display-driver x11 --audio-driver Dummy --rendering-method gl_compatibility \
     --rendering-driver $r --render-thread $t --resolution 1280x720 --path godot --script res://sim_native/pi_bench4.gd \
     -- --client deck --battle 60 --distance 6000 --warmup 60 --frames 120 --size 1280x720) > $O/$n/game.log 2>&1 < /dev/null
  echo "$n rc=$? $(command-fan-max status)" >> $O/fan.txt
}
run es-separate separate opengl3_es 0
run gl-separate-gdb separate opengl3 1
run gl-safe-gdb safe opengl3 1
echo done > $O/done

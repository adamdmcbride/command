#!/bin/bash
# (1) Godot on ES with my g79 kit loaded through an EGL vendor JSON + LD_LIBRARY_PATH (the perf
# lane's ES failure), 90 s; (2) Godot on desktop GL (system Mesa, safe thread) under valgrind
# memcheck, 15 min, for the first invalid write behind the heap corruption.
cd ~/claude-gl46; O=$PWD/gdgl3; rm -rf $O; mkdir -p $O
echo "[start] $(command-fan-max status)" > $O/fan.txt
SRC=/run/command-carrier/home/john/command-build/src; G=$HOME/claude-pi/bin/godot-clock3
x=$(pgrep -x plasmashell | head -1); d=$(sudo -n cat /proc/$x/environ | tr '\0' '\n' | sed -n 's/^DISPLAY=//p')
B=$SRC/godot/bin; mountpoint -q $B || { sudo -n mount --bind ~/claude-pi/gdbin $B && trap "sudo -n umount $B" EXIT; }
K=$PWD/g79/kit; echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$K/libEGL_mesa.so.0\"}}" > $O/egl.json
run() { # name thread driver timeout [prefix...] -- [env...]
  local n=$1 t=$2 r=$3 to=$4; shift 4; local pre=(); while [[ $1 != -- ]]; do pre+=("$1"); shift; done; shift
  mkdir -p $O/$n/home
  (cd $SRC && env -u WAYLAND_DISPLAY -u LD_LIBRARY_PATH -u LIBGL_DRIVERS_PATH -u __EGL_VENDOR_LIBRARY_FILENAMES \
     XDG_RUNTIME_DIR=/run/command-kde DISPLAY=${d:-:0} HOME=$O/$n/home GODOT_COMMAND_QUALITY=pi4 GODOT_BAR_QUALITY=pi4 \
     COMMAND_GL_SAY=1 PI_ADD=pi_add.gd PI_DO=nosel __GLX_VENDOR_LIBRARY_NAME=mesa MESA_SHADER_CACHE_DISABLE=true "$@" \
     timeout --foreground $to "${pre[@]}" $G --display-driver x11 --audio-driver Dummy --rendering-method gl_compatibility \
     --rendering-driver $r --render-thread $t --resolution 1280x720 --path godot --script res://sim_native/pi_bench4.gd \
     -- --client deck --battle 60 --distance 6000 --warmup 60 --frames 120 --size 1280x720) > $O/$n/game.log 2>&1 < /dev/null
  echo "$n rc=$? $(command-fan-max status)" >> $O/fan.txt
}
run es-g79 separate opengl3_es 90 -- __EGL_VENDOR_LIBRARY_FILENAMES=$O/egl.json LD_LIBRARY_PATH=$K
run vg-gl-safe safe opengl3 900 valgrind --tool=memcheck --undef-value-errors=no --num-callers=30 --error-limit=no \
  --log-file=$O/vg.txt --
echo done > $O/done

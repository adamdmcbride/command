#!/bin/bash
# Godot render targets on the Pi GPU (one lock hold, ~2 min): godot_fbo (surfaceless EGL) and
# godot_fbo_glx (GLX on KDE's X server :0, Godot's context, main + second thread), on the system
# Mesa (/opt/command-os/mesa-command = prefix-next) and on my g79 kit. MESA_DEBUG=1 prints GL errors.
cd ~/claude-gl46
echo "[start] $(command-fan-max status)" > gfbo.txt
P=/opt/command-os/mesa-command/lib K=$PWD/g79/kit
o=$PWD/gfbo-env; mkdir -p $o/home $o/dri
egl() { # name libdir
  echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$2/libEGL_mesa.so.0\"}}" > $o/egl-$1.json
  echo "=== egl $1 ($2)" >> gfbo.txt
  env HOME=$o/home __EGL_VENDOR_LIBRARY_FILENAMES=$o/egl-$1.json LD_LIBRARY_PATH=$2 MESA_SHADER_CACHE_DISABLE=true MESA_DEBUG=1 \
    timeout 120 ./godot_fbo >> gfbo.txt 2>&1; echo "rc=$?" >> gfbo.txt
}
egl system $P
egl g79 $K
x=$(pgrep -x plasmashell | head -1); d=$(sudo -n cat /proc/$x/environ 2>/dev/null | tr '\0' '\n' | sed -n 's/^DISPLAY=//p')
echo "=== glx system (DISPLAY=${d:-none}, as the game: __GLX_VENDOR_LIBRARY_NAME=mesa)" >> gfbo.txt
env DISPLAY=${d:-:0} HOME=$o/home __GLX_VENDOR_LIBRARY_NAME=mesa MESA_SHADER_CACHE_DISABLE=true MESA_DEBUG=1 \
  timeout 120 ./godot_fbo_glx >> gfbo.txt 2>&1; echo "rc=$?" >> gfbo.txt
# g79 through GLX: the system libGLX_mesa and DRI shim, g79's libgallium.
cp -a $P/dri/libdril_dri.so $o/dri/ 2>/dev/null; for f in $P/dri/*_dri.so; do [ -L "$f" ] && ln -sf libdril_dri.so $o/dri/$(basename $f); done
mkdir -p $o/g79lib; ln -sf $P/libGLX_mesa.so.0 $o/g79lib/; for f in $K/*; do ln -sf $f $o/g79lib/; done
echo "=== glx g79 (system GLX loader + DRI shim, g79 libgallium)" >> gfbo.txt
env DISPLAY=${d:-:0} HOME=$o/home __GLX_VENDOR_LIBRARY_NAME=mesa LD_LIBRARY_PATH=$o/g79lib LIBGL_DRIVERS_PATH=$o/dri \
  MESA_SHADER_CACHE_DISABLE=true MESA_DEBUG=1 LIBGL_DEBUG=verbose \
  timeout 120 ./godot_fbo_glx >> gfbo.txt 2>&1; echo "rc=$?" >> gfbo.txt
echo "[end] $(command-fan-max status)" >> gfbo.txt
echo done > gfbo-done

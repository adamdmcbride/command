#!/bin/bash
# Pi: one glcts case under a private kwin + Xwayland with a private Mesa kit. gltry.sh KIT CASE [extra glcts args]
set -u
kit=$HOME/claude-combined/$1; case=$2; shift 2
gfx=/opt/command-os/graphics/current; gfx_real=$(readlink -f $gfx); bin=$HOME/cts-combined/bin
o=$HOME/claude-combined/try; mkdir -p $o
cat > $o/inner.sh <<W
#!/bin/sh
Xwayland :91 -noreset -nolisten tcp >$o/xw.log 2>&1 &
xw=\$!; for i in \$(seq 100); do [ -S /tmp/.X11-unix/X91 ] && break; sleep 0.1; done
export DISPLAY=:91
cd $HOME/claude-combined/glcts && env __EGL_VENDOR_LIBRARY_FILENAMES=$kit/egl.json LD_LIBRARY_PATH=$kit MESA_SHADER_CACHE_DISABLE=true ./glcts --deqp-case='$case' --deqp-log-filename=$o/try.qpa --deqp-log-images=disable --deqp-watchdog=enable $* >$o/out.txt 2>&1
echo rc=\$? >>$o/out.txt; kill \$xw
W
chmod 700 $o/inner.sh
timeout 300 env __EGL_VENDOR_LIBRARY_FILENAMES="$gfx/share/glvnd/egl_vendor.d/50_mesa.json" LIBGL_DRIVERS_PATH="$gfx/lib/dri" GBM_BACKENDS_PATH="$gfx/lib/gbm" LD_LIBRARY_PATH="$bin:$gfx/lib" \
  bwrap --dev-bind / / --ro-bind "$bin/libgallium-27.0.0-devel.so" "$gfx_real/lib/libgallium-27.0.0-devel.so" --die-with-parent -- \
  dbus-run-session kwin_wayland --virtual --width 1280 --height 720 --socket claude-gl --exit-with-session $o/inner.sh >$o/kwin.log 2>&1
grep -E "Test case|Pass|Fail|NotSupported|rc=|Error|error|Not supported|DONE|Test run totals" $o/out.txt | head -20

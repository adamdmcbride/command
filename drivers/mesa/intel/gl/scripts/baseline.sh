#!/bin/bash
# Mac: baseline queries (run under mac-gpu.sh). Codex's mesa27 launcher = the current Mac stack.
D=$HOME/claude-intel-gl; cd $D
echo "== i915caps"; ./bin/i915caps
echo "== EGL surfaceless (mesa27)"; ~/.local/bin/mesa27 eglinfo -p surfaceless 2>&1
echo "== EGL gbm (mesa27)"; ~/.local/bin/mesa27 eglinfo -B -p gbm 2>&1
echo "== EGL surfaceless limits (mesa27)"; ~/.local/bin/mesa27 eglinfo -l -a glcore -p surfaceless 2>&1 | sed -n '/OpenGL core profile limits/,$p' | head -120
echo "== clinfo (system)"; clinfo 2>&1 | head -20
echo "== VA (system libva + i965, via ffmpeg)"; HOME=$D/home ffmpeg -hide_banner -v verbose -init_hw_device vaapi=va:/dev/dri/renderD128 -f lavfi -i testsrc=size=64x64:rate=1 -frames:v 1 -f null - 2>&1 | grep -i -E 'vaapi|va_|driver|libva' | head

#!/bin/bash
# Runs on the Pi, in a gap: our newer driver (Mesa main + tile fetch) and the engine that uses it, old against new.
#   mesa_test.sh KIT      KIT = the folder with mesa-main2-pi.tgz, godot-fetch and fetch_probe/ (rsync it from the M5)
# Nothing is installed: the driver stays in ~/command-build/mesa-main2. Ends MESA_TEST_PASS or MESA_TEST_FAIL why.
C=$HOME/command-build; K=$(cd "$1" && pwd) || exit 1; O=$C/logs; mkdir -p "$O"
rm -rf "$C/mesa-main2"; tar -xzf "$K/mesa-main2-pi.tgz" -C "$C" || { echo MESA_TEST_FAIL unpack; exit 1; }
menv(){ m=$C/$1; echo "LD_LIBRARY_PATH=$m/lib LIBGL_DRIVERS_PATH=$m/lib/dri GBM_BACKENDS_PATH=$m/lib/gbm __EGL_VENDOR_LIBRARY_FILENAMES=$(ls $m/share/glvnd/egl_vendor.d/*.json) MESA_SHADER_CACHE_DIR=$C/testhome/shaders-$1"; }
OWN=$(menv mesa); NEW=$(menv mesa-main2); chmod +x "$K/godot-fetch"; OLDG=${OLDG:-$C/bin/godot-lean}
probe(){ n=$1; g=$2; e=$3; shift 3; env HOME=$C/testhome XDG_RUNTIME_DIR=/run/user/1000 DISPLAY=:0 XAUTHORITY=/home/john/.Xauthority $e timeout 120 $g --path "$K/fetch_probe" --rendering-method gl_compatibility --resolution 1920x1080 --script probe.gd -- "$O/fetch-$n.png" "$@" > "$O/fetch-$n.log" 2>&1; grep '^FETCH_PROBE' "$O/fetch-$n.log" || { echo "MESA_TEST_FAIL probe $n"; grep -iE 'error|abort|signal' "$O/fetch-$n.log" | head -6; return 1; }; }
( flock 9
# One small picture first: the driver loads, is the right one, draws, and reads the tile. Nothing else runs until it does.
env $NEW timeout 60 python3 "$K/one_draw.py" --fetch --version 27.0 > "$O/one_draw.log" 2>&1; tail -18 "$O/one_draw.log"; grep -q '^ONE_DRAW_PASS' "$O/one_draw.log" || { echo MESA_TEST_FAIL one_draw; exit 1; }
[ -z "$ONE_DRAW_ONLY" ] || exit 0
probe own "$OLDG" "$OWN" || exit 1
probe main "$OLDG" "$NEW" "$O/fetch-own.png" || exit 1
probe glt "$OLDG" "$NEW mesa_glthread=true" "$O/fetch-own.png" || exit 1
probe fetch0 "$K/godot-fetch" "$NEW GODOT_GL_TILE_FETCH=0" "$O/fetch-own.png" || exit 1
probe fetch1 "$K/godot-fetch" "$NEW" "$O/fetch-own.png" || exit 1
) 9>/tmp/pi1.lock || exit 1
[ -z "$ONE_DRAW_ONLY" ] || exit 0
wrong=$(grep -l '^FETCH_PROBE.*DIFFERENT' "$O"/fetch-{main,glt,fetch0,fetch1}.log | xargs -n1 basename 2>/dev/null | tr '\n' ' ')
[ -z "$wrong" ] || { echo "MESA_TEST_FAIL picture: $wrong"; exit 1; }
# The game, with one Godot and one driver, each old row beside its new one (ab2.sh takes its own care of the heat).
# glt = OpenGL on its own thread; noerr = without OpenGL's own checks. Both are settings, no rebuild.
cd $C; GODOT=$OLDG bash ab2.sh mesa1.txt pi4 60 "main|$NEW" "glt|$NEW mesa_glthread=true" "noerr|$NEW MESA_NO_ERROR=1"
[ -n "$NO_FETCH" ] || GODOT=$K/godot-fetch bash ab2.sh mesa2.txt pi4 60 "fetch0|$NEW GODOT_GL_TILE_FETCH=0" "fetch1|$NEW"
grep -h '^AB ' mesa1.txt mesa2.txt | cut -c1-330
n=5; [ -z "$NO_FETCH" ] || n=3
[ "$(cat mesa1.txt $([ -n "$NO_FETCH" ] || echo mesa2.txt) | grep -c 'rc=0')" = $n ] && echo MESA_TEST_PASS || echo MESA_TEST_FAIL battle

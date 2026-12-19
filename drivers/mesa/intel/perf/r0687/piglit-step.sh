#!/bin/bash
# piglit-step.sh KITGL RESULTS OUTDIR — one hold of piglit "all" (GBM platform) on the bundled crocus:
# a fresh run the first time, `piglit resume` afterwards. Exit 0 once the run has written its results file.
# waffle's surfaceless_egl fails eglInitialize on this Mac, so piglit runs on PIGLIT_PLATFORM=gbm. If the staged
# waffle has no working GBM platform yet, write OUTDIR/piglit.harness and exit 0 (conf.sh records a harness skip).
set -u; K=$1; PR=$2; O=$3; PG=$HOME/claude-intel-gl/piglit
export LD_LIBRARY_PATH=$PG/waffle-gbm/lib:$PG/waffle/lib:$PG/build/lib:$K/lib LIBGL_DRIVERS_PATH=$K/lib/dri GBM_BACKENDS_PATH=$K/lib/gbm \
  __EGL_VENDOR_LIBRARY_FILENAMES=$K/share/glvnd/egl_vendor.d/50_mesa.json __GLX_VENDOR_LIBRARY_NAME=mesa \
  HOME=$O/home PIGLIT_PLATFORM=gbm PIGLIT_BUILD_DIR=$PG/build PIGLIT_SOURCE_DIR=$PG/src PYTHONPATH=$PG/py \
  XDG_CACHE_HOME=$O/cache MESA_SHADER_CACHE_DIR=$O/cache
mkdir -p "$HOME"; cd "$PG/src"
if [ "${4:-}" = summary ]; then exec python3 ./piglit summary console -s "$PR"; fi
if [ ! -d "$PR" ]; then rm -f "$O/piglit.harness"
  # smoke check before the long run: glinfo on the GBM platform (waffle-gbm, libgbm from the kit)
  timeout 60 "$PG/build/bin/glinfo" -auto > "$O/piglit-smoke.txt" 2>&1; src=$?
  if [ $src != 0 ] || grep -qi 'eglInitialize' "$O/piglit-smoke.txt"; then
    echo "piglit smoke (glinfo, PIGLIT_PLATFORM=gbm) rc=$src: $(grep -i -m1 'egl\|error' "$O/piglit-smoke.txt" | cut -c1-160) $(date -u +%FT%TZ)" > "$O/piglit.harness"; exit 0; fi
fi
if [ -d "$PR" ]; then python3 ./piglit resume "$PR"; else python3 ./piglit run -c -j4 --timeout 60 all "$PR"; fi
ls "$PR"/results.json* >/dev/null 2>&1

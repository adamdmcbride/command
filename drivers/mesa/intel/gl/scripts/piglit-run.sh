#!/bin/bash
# Mac (inside mac-gpu.sh): piglit (waffle GBM by default; PIGLIT_WAFFLE=surfaceless for the old waffle surfaceless_egl, which fails eglInitialize here even on the CPU shim) on one GL kit.  piglit-run.sh TAG PROFILE -t REGEX...
set -u
TAG=$1; PROF=$2; shift 2
. $HOME/claude-intel-gl/scripts/kit-env.sh
P=$HOME/claude-intel-gl/piglit
WL=$P/waffle-gbm/lib; PF=gbm; [ "${PIGLIT_WAFFLE:-gbm}" = surfaceless ] && { WL=$P/waffle/lib; PF=surfaceless_egl; }
export HOME=$HOME/claude-intel-gl/home MESA_SHADER_CACHE_DISABLE=true PIGLIT_PLATFORM=$PF \
  PIGLIT_BUILD_DIR=$P/build PIGLIT_SOURCE_DIR=$P/src PYTHONPATH=$P/py LD_LIBRARY_PATH=$WL:$P/build/lib:$LD_LIBRARY_PATH
R=/home/deck/claude-intel-gl/logs/piglit-$TAG; rm -rf $R
cd $P/src && timeout 1100 python3 ./piglit run -c -j4 --timeout 60 $PROF "$@" $R > $R.out 2>&1
python3 ./piglit summary console -s $R 2>&1 | tail -n 14

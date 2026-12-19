#!/bin/bash
# Mac: run a GL+CL program (interop) against a GL kit (KIT) and a rusticl kit (CLKIT), inside mac-gpu.sh.
#   KIT=~/claude-intel-gl/kit-glB3 CLKIT=~/claude-intel-gl/cld3 glcl-run.sh PROGRAM [ARGS...]
set -u
. $HOME/claude-intel-gl/scripts/kit-env.sh
export LD_LIBRARY_PATH=$CLKIT/lib:$LD_LIBRARY_PATH
export RUSTICL_ENABLE=crocus OCL_ICD_VENDORS=$CLKIT/etc/OpenCL/vendors
export HOME=$HOME/claude-intel-gl/home MESA_SHADER_CACHE_DISABLE=true
exec "$@"

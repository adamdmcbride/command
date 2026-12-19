#!/bin/bash
# Mac: run one OpenCL program against a private rusticl-on-crocus kit (inside mac-gpu.sh).
#   KIT=~/claude-intel-gl/kit-cl1 cl-run.sh PROGRAM [ARGS...]
set -u
. $HOME/claude-intel-gl/scripts/kit-env.sh
export RUSTICL_FEATURES=${RUSTICL_FEATURES:-fp64} RUSTICL_ENABLE=crocus HOME=$HOME/claude-intel-gl/home
export OCL_ICD_VENDORS=$KIT/etc/OpenCL/vendors
exec "$@"

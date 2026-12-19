#!/bin/bash
# Mac: run one GL/EGL program against a private crocus kit (inside mac-gpu.sh).
#   KIT=~/claude-intel-gl/kit-glB gl-run.sh PROGRAM [ARGS...]
set -u
. $HOME/claude-intel-gl/scripts/kit-env.sh
export HOME=$HOME/claude-intel-gl/home MESA_SHADER_CACHE_DISABLE=true
exec "$@"

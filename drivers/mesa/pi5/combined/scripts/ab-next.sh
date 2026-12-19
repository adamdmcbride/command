#!/usr/bin/env bash
# Pi: after ab.sh, run the GL and ES lists on the newest driver (kit-next: speed merge + ingest + SPIR-V count fix + clip). Nothing installed.
set -uo pipefail
C=$HOME/claude-combined; L=$C/lists
until [ -e $C/ab/ALL_DONE ]; do sleep 60; done
  bash $C/run-list.sh gl $C/kit-next $L/gl.txt $C/ab/kit-next-gl --deqp-gl-config-name=rgba8888d24s8ms0 --deqp-surface-width=64 --deqp-surface-height=64
  bash $C/run-list.sh gl $C/kit-next $L/es.txt $C/ab/kit-next-es --deqp-gl-config-name=rgba8888d24s8ms0 --deqp-surface-width=256 --deqp-surface-height=256
touch $C/ab/SPEED_DONE

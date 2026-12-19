#!/bin/bash
# chain12: the es-xfb list on kit-f11 (vendor json paths fixed).
P=$HOME/claude-standards; O=$P/runs/n1219
BOX=900 bash $P/pi-batch.sh $P/kit-f11 $O/f11 "es-xfb" > $O/f11-xfb.log 2>&1
echo CHAIN12_DONE >> $O/f11/summary.txt

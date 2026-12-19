#!/bin/bash
# chain11a (runs inside one GPU lock, under 19 min): P030 EGLImage probe, the TFU client route through kwin,
# TFU GetImage at 4K, and Main Still Picture through VA.
P=$HOME/claude-standards; O=$P/runs/n1219; cd $P
echo "CMA_FREE_KB $(awk "/CmaFree/{print \$2}" /proc/meminfo)" > $O/p030gl.txt
timeout 300 ./p030gl.sh >> $O/p030gl.txt 2>&1
timeout 150 ./chain9.sh
CLIPS="3840x2160 main 60 120;3840x2160 main10 60 120;1920x1080 main 60 120" timeout 540 ./va-tfu.sh > $O/va-tfu-4k.txt 2>&1
{ timeout 60 ./va-msp2.sh kit-va; timeout 60 ./va-msp2.sh kit-va4; } > $O/va-msp2.txt 2>&1

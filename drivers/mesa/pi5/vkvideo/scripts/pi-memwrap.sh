#!/bin/bash
# Pi: runs one round script with memory and buffer-reuse accounting around it.
#   pi-memwrap.sh SCRIPT KIT   (inside the lock)
set -u
D=$HOME/claude-vkvideo; S=$1; KIT=$2
mem() { echo "MEM $1 $(grep -E '^(CmaFree|CmaTotal|MemAvailable):' /proc/meminfo | tr -s ' ' | tr '\n' ' ')dmabufs=$(ls /sys/kernel/dmabuf/buffers 2>/dev/null | wc -l) dmabuf_bytes=$(cat /sys/kernel/dmabuf/buffers/*/size 2>/dev/null | awk '{s+=$1} END{print s+0}')"; }
touch $D/.mark-$KIT-$(basename $S); mark=$D/.mark-$KIT-$(basename $S)
mem before
bash $D/scripts/$S $KIT
mem after
files=$(find $D/out $D/cts-* -newer $mark -type f \( -name '*.err' -o -name '*.out' \) 2>/dev/null)
echo "REUSE_WARNINGS $(cat $files 2>/dev/null | grep -c 'decoder memory exhausted') CREATE_BUFS_FAILED $(cat $files 2>/dev/null | grep -c 'CREATE_BUFS failed') DECODER_ERRORS $(cat $files 2>/dev/null | grep -c 'decoder reported an error') UNDECODABLE $(cat $files 2>/dev/null | grep -c 'cannot be decoded') DPB_CHECK_FAILED $(cat $files 2>/dev/null | grep -c 'failing DPB image creation') files=$(echo $files | wc -w)"

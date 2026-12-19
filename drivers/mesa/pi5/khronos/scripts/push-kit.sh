#!/bin/bash
# M3 (coordinating Mac): streams a kit from the M5 work dir to the Pi or the MacBook without storing it
# here, then checks its sha256 on the far side. Usage: push-kit.sh <kit file name> <pi|mac>
set -euo pipefail
F=$1; W=Developer/command-build/command-os/work/claude-khronos
case $2 in pi) R=(ssh pi5-command);; mac) R=(ssh -F $HOME/.ssh/command_mbp.conf command-mbp);; *) exit 2;; esac
want=$(ssh m5 "shasum -a 256 $W/$F" | cut -d' ' -f1)
ssh m5 "cat $W/$F" | "${R[@]}" "mkdir -p ~/claude-khronos/kits && cat > ~/claude-khronos/kits/$F"
got=$("${R[@]}" "sha256sum ~/claude-khronos/kits/$F" | cut -d' ' -f1)
[ "$want" = "$got" ] && echo "PUSHED $F to $2 sha256 $got" || { echo "MISMATCH $F $want $got"; exit 1; }

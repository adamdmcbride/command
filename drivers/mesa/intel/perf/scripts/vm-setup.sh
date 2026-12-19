#!/bin/bash
# M5 Lima guest: this lane's own Mesa tree and sysroot.
# Base = claude-elk/mesa (upstream 7fb148e3 + Codex core27 + On-N = native-v source) with the elk lane's
# experimental hsw-l3-dc patch reversed, so it equals the source of the Mac's native-v / CF Crocus.
set -u
W=/mnt/command-os/work/claude-intel-perf; E=/mnt/command-os/work/claude-elk; GL=/mnt/command-os/work/claude-intel-gl
mkdir -p $W && cd $W
[ -d base ] || { cp -a $E/mesa base && (cd base && git apply -R /mnt/command-os/work/claude-hsw-l3-dc.patch) || { echo "SETUP_FAIL base"; exit 1; }; }
[ -d base/.git ] || (cd base && git init -q && git add -A && git -c user.name=claude -c user.email=claude@local commit -qm base-native-v) || { echo "SETUP_FAIL git"; exit 1; }
[ -d sys64 ] || cp -a $GL/capsule/sys64 sys64 || { echo "SETUP_FAIL sys64"; exit 1; }
sed "s#$GL/capsule/sys64#$W/sys64#g" $GL/cross-gl64.ini > cross-gl64.ini
grep -q claude-intel-gl cross-gl64.ini && { echo "SETUP_FAIL cross refers to intel-gl"; exit 1; }
echo "SETUP_OK $(cd base && git rev-parse --short HEAD) $(du -sh $W | cut -f1)"

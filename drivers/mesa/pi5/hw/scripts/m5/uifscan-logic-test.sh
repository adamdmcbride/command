#!/bin/bash
# Logic test of uifscan.sh in the M5 guest: fake uifscan, fake param, own lock; no GPU, no vc4.
T=/tmp/uiftest.$$; mkdir -p $T/h/bin $T/sys; S=$(dirname "$0")
sed "s#H=/home/steamos/claude-hw#H=$T/h#; s#LOCK=/home/steamos/claude-gpu.lock#LOCK=$T/lock#; s#param=/sys/module/vc4/parameters/uif_pitch_mode#param=$T/sys/p#; s#dmesg | grep -c#cat /dev/null | grep -c#; s#dmesg | tail -20#true#; s#command -v command-fan-max#command -v no-fan-tool#" $S/orig.sh > $T/u.sh
cat > $T/h/bin/uifscan <<F
#!/bin/bash
m=\$(cat $T/sys/p); echo "UIFSCAN fake \$@ mode=\$m"
[ "\$1" = --dry ] && exit 0; [ \$m = 2 ] && exit 0; [ \$m = 1 ] && sleep 5; exit 5
F
chmod +x $T/h/bin/uifscan; echo 0 > $T/sys/p
echo "--- free lock"; MODETIMEOUT=2 LOCKWAIT=3 bash $T/u.sh 2>&1 | grep -v "^UIFSCAN fake"
echo "--- busy lock"; flock $T/lock sleep 8 & sleep 0.5; MODETIMEOUT=2 LOCKWAIT=3 bash $T/u.sh; echo "outer rc=$?"; wait; rm -rf $T

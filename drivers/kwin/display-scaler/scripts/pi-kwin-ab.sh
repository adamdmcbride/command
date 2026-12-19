#!/bin/bash
# A/B of the patched and unpatched KWin 6.6.2 test builds on the Pi 5 for the tests that failed.
set -u; cd "$(dirname "$0")"
export HOME=$PWD/home XDG_RUNTIME_DIR=$PWD/xdg QT_QPA_PLATFORM=offscreen LANG=C.UTF-8
unset WAYLAND_DISPLAY DISPLAY DBUS_SESSION_BUS_ADDRESS
rm -rf home xdg && mkdir -p home && mkdir -m 700 xdg
log=ab.txt; : > $log; echo "$(command-fan-max status)" | tee -a $log
for i in 1 2 3 4 5; do for tree in bin base/bin; do
  temp=$(cat /sys/class/thermal/thermal_zone0/temp); [ "$temp" -gt 80000 ] && { echo "stop $temp" | tee -a $log; exit; }
  LD_LIBRARY_PATH=$PWD/$tree nice -n 5 timeout 120 dbus-run-session $PWD/$tree/testFifo > fifo.$i.${tree%%/*}.log 2>&1
  echo "testFifo run $i ${tree} rc=$? $(grep -E '^Totals' fifo.$i.${tree%%/*}.log) $(grep -E '^FAIL!' fifo.$i.${tree%%/*}.log | cut -c1-80 | tr '\n' ' ')" | tee -a $log
done; done
LD_LIBRARY_PATH=$PWD/base/bin timeout 120 base/bin/testColorspaces > colorspaces.base.log 2>&1
echo "testColorspaces base/bin rc=$? $(grep -E '^Totals' colorspaces.base.log) $(grep -c '^PASS' colorspaces.base.log) passes before exit; $(grep -m1 -oE 'eglInitialize failed|Received signal 11' colorspaces.base.log)" | tee -a $log
echo "$(command-fan-max status)" | tee -a $log

#!/bin/bash
# R-0670: run KWin 6.6.2+0001-0005 tests that need a render node on the Pi 5, from a private copy of
# the test build's bin/ directory. Each test starts its own KWin on the virtual backend with its own
# Wayland socket and D-Bus session; nothing touches the desktop's KWin, its display or /usr.
# Run under: flock ~/claude-gpu.lock command-fan-max -- ./pi-gpu-tests.sh
set -u
cd "$(dirname "$0")"
B=$PWD/bin
export HOME=$PWD/home XDG_RUNTIME_DIR=$PWD/xdg LD_LIBRARY_PATH=$B QT_QPA_PLATFORM=offscreen LANG=C.UTF-8
unset WAYLAND_DISPLAY DISPLAY DBUS_SESSION_BUS_ADDRESS
rm -rf home xdg && mkdir -p home && mkdir -m 700 xdg
log=results.txt; : > $log
echo "host $(uname -n) kernel $(uname -r) $(command-fan-max status)" | tee -a $log
for t in testP030Formats testColorspaces testSceneOpenGLES testSceneOpenGL testSubsurface testFifo; do
  temp=$(cat /sys/class/thermal/thermal_zone0/temp)
  [ "$temp" -gt 80000 ] && { echo "stop: $temp mC" | tee -a $log; break; }
  case $t in testP030Formats|testColorspaces) run=("$B/$t") ;; *) run=(dbus-run-session "$B/$t") ;; esac
  nice -n 5 timeout 300 "${run[@]}" > "$t.log" 2>&1; rc=$?
  echo "$t rc=$rc temp=$temp $(command-fan-max status | grep -o 'fan=[^ ]*') $(grep -E '^Totals' "$t.log" | tr '\n' ' ')" | tee -a $log
done

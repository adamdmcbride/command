#!/bin/bash
# show.sh TITLE FILE... : R-0684/R-0685. A job's output on the MacBook screen in the live desktop
# session (from session-env.sh), following FILEs. Prints the terminal PID (stop by that PID only),
# or NO_SESSION.
t=$1; shift; for f in "$@"; do touch "$f"; done
. "$(dirname "$0")/session-env.sh"; [ $SESSION_OK = 1 ] || { echo NO_SESSION; exit 1; }
O=/opt/commandos/omarchy/root
if command -v konsole >/dev/null; then term=(konsole -p tabtitle="Intel VK: $t" -e tail -n 100 -F "$@")
elif command -v foot >/dev/null; then term=(foot -T "Intel VK: $t" tail -n 100 -F "$@")
else term=($O/usr/lib/ld-linux-x86-64.so.2 --library-path $O/usr/lib $O/usr/bin/foot -T "Intel VK: $t" tail -n 100 -F "$@"); fi
QT_QPA_PLATFORM=wayland LANG=C.UTF-8 setsid "${term[@]}" >/dev/null 2>&1 < /dev/null &
echo $!

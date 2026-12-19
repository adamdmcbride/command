#!/bin/bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${1:?new directory}; mkdir -m700 "$out"; cd "$out"
export HOME="$PWD/home" XDG_CACHE_HOME="$PWD/cache" XDG_RUNTIME_DIR="$PWD/runtime"
mkdir -m700 "$HOME" "$XDG_CACHE_HOME" "$XDG_RUNTIME_DIR"
ulimit -c 0
app=${2:-"$here/presentation-client"}
mkdir -m 1777 tmp; mkdir -m 1777 tmp/.X11-unix
# Use the process's preselected driver, else the installed Command default.
run=(/usr/local/bin/command-os-graphics --)
[[ -z ${COMMAND_TEST_GRAPHICS:-} ]] || run=("$COMMAND_TEST_GRAPHICS")
timeout -k 2 15 "${run[@]}" bwrap --die-with-parent --dev-bind / / --bind "$PWD/tmp" /tmp -- dbus-run-session -- "$here/gamescope-pi-rgb" --backend headless -w 320 -h 240 -W 640 -H 480 -r 60 -F "${FILTER:-linear}" --force-composition -T "$PWD/timing.stats" -- "$app" >trial.log 2>&1 || echo "$?" >trial.exit
if [[ -s tmp/gamescope.png ]]; then cp tmp/gamescope.png composed.png; fi
sed -E 's/\x1B\[[0-9;]*[mK]//g' trial.log | tail -20

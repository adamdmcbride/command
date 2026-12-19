#!/bin/bash
# MacBook: start run-cts.sh as a user unit (MAC=1: mac-run.sh locks + heat guard per part).
# Usage: mac-cts.sh <unit suffix> <version> [part regex]   Output: ~/claude-khronos/logs/webgl-<suffix>.out
S=$1; shift
export XDG_RUNTIME_DIR=/run/user/1000
systemd-run --user --unit=claude-khronos-webgl-$S --collect --setenv=MAC=1 \
  /bin/bash -c 'exec "$0" "$@" > "$HOME/claude-khronos/logs/webgl-'$S'.out" 2>&1' "$HOME/claude-khronos/webgl/run-cts.sh" "$@"

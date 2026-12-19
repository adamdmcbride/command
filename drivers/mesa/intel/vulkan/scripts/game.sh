#!/bin/bash
# game.sh W H CMD... : R-0686. Every game run on the MacBook goes through Gamescope, nested in the
# live desktop session on the real screen (env from session-env.sh), uncapped (no frame limit,
# immediate flips). Run it inside bin/gpurun.sh (lock, temperature guard, timeout) like any GPU job.
w=$1; h=$2; shift 2
. "$(dirname "$0")/session-env.sh"; [ $SESSION_OK = 1 ] || { echo NO_SESSION; exit 1; }
exec /usr/bin/gamescope -w "$w" -h "$h" -W "$w" -H "$h" --framerate-limit 0 --immediate-flips -- "$@"

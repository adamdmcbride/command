#!/bin/bash
# tests/sheet.sh OUT.jpg COLUMNS WIDTH PICTURES...
set -eu
cd "$(dirname "$0")/.."
[[ $# -ge 4 ]] || exit 64
exec tests/gpu.sh headless --script res://tests/sheet.gd -- "$@"

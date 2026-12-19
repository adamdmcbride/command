#!/bin/bash
# Use only on a private staging tree before building the ARM64 kernel.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "${1:?kernel staging tree}" && pwd)
mode=${2:---check}
case "$mode" in --check|--apply) ;; *) exit 2;; esac
python3 -B "$here/verify.py" "$src"
if [[ $mode == --apply ]]; then
    for patchfile in "$here"/000*.patch; do
        patch -s -f -F0 -p1 -d "$src" <"$patchfile"
    done
    for patchfile in "$here"/000*.patch; do
        patch -R -s -f -F0 -p1 --dry-run -d "$src" <"$patchfile"
    done
fi

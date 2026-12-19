#!/bin/sh
# Build diskless test programs and check their pins. No emulation or installation.
set -eu
if [ "$#" -ne 3 ]; then
    echo "Usage: sh build.sh /absolute/path/to/zig /absolute/patched/linux /absolute/new/workdir" >&2
    exit 2
fi
zig=$1
uapi=$2/include/uapi
work=$3
for path in "$zig" "$uapi" "$work"; do
    case "$path" in /*) ;; *) echo 'absolute paths required' >&2; exit 2 ;; esac
done
cd "$(dirname "$0")"
src=$(cd ../../../../.. && pwd -P)
drm=$(dirname "$zig")/lib/libc/include/any-linux-any/drm
test -f "$drm/drm.h"
test -f "$uapi/drm/v3d_drm.h"
test "$("$zig" version)" = 0.17.1
python3 -IB - "$src" "$work" <<'PY'
from pathlib import Path
import sys
src, work = map(lambda s: Path(s).resolve(), sys.argv[1:])
if work == src or src in work.parents:
    raise SystemExit("use a new directory outside the checkout")
work.mkdir(mode=0o700)
PY
export ZIG_GLOBAL_CACHE_DIR="$work/global" ZIG_LOCAL_CACHE_DIR="$work/local" TMPDIR="$work"
"$zig" cc -target aarch64-linux-musl -static -Os -s -Wall -Wextra -Werror init.c -o "$work/init"
(
    cd ..
    "$zig" cc -target aarch64-linux-musl -pthread -static -Os -s -std=c11 -Wall -Wextra -Werror \
        -I"$uapi" -I"$drm" -DDRM_V3D_GPUVM=1 -DV3D_SMOKE_MOCK=1 v3d_vm_smoke.c -o "$work/tester"
)
python3 -IB verify.py --source-root "$src" --init "$work/init" --tester "$work/tester" \
    --main-patch ../../kernel.patch --mock-patch ../qemu.patch --tester-source ../v3d_vm_smoke.c \
    --header "$uapi/drm/v3d_drm.h" --scratch "$work/static"

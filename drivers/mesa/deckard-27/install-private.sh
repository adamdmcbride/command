#!/bin/bash
# Add the signed-off driver build to an offline Command image. Host selection is set by the image integration.
set -euo pipefail
(( $# == 2 )) || { echo "usage: $0 mounted-command-root command-mesa-27.tar.zst" >&2; exit 2; }
root=$(realpath "$1"); archive=$(realpath "$2"); here=$(cd "$(dirname "$0")" && pwd)
[[ $root != / ]] && grep -Eq '^ID="?steamos"?$' "$root/usr/lib/os-release" || { echo "Expected offline SteamOS root" >&2; exit 1; }
sum=$(cut -d' ' -f1 "$here/receipts/archive.sha256")
[[ $sum =~ ^[0-9a-f]{64}$ ]]
printf '%s  %s\n' "$sum" "$archive" | sha256sum -c -
parent="$root/opt/command-os"; install -d "$parent"; exec 8>"$parent/.mesa-install.lock"; flock 8
dest="$parent/mesa27"
previous=6764cae9f35bf4e58682cd19975162160b69c553d8217d9a99caf3430e89cf9d
backup="$parent/mesa27-original-6764cae9"
upgrade=false
if [[ -e $dest || -L $dest ]]; then
    if [[ ! -L $dest && -f $dest/.archive-sha256 && $(cat "$dest/.archive-sha256") == "$sum" ]]; then exit 0; fi
    if [[ ! -L $dest && -f $dest/.archive-sha256 && $(cat "$dest/.archive-sha256") == "$previous" && ! -e $backup && ! -L $backup ]]; then
        upgrade=true
    else
        echo "Existing mesa27 directory has a different origin" >&2; exit 1
    fi
fi
tmp=$(mktemp -d "$parent/.mesa27.XXXXXXXX")
# On exchange the old tree becomes the temporary path. Preserve it on a failed backup rename.
trap 'if [[ -d $tmp && -f $tmp/.archive-sha256 && $(cat "$tmp/.archive-sha256") == "$previous" ]]; then echo "Preserved previous driver at $tmp" >&2; else rm -rf -- "$tmp"; fi' EXIT
tar --zstd --no-same-owner -xf "$archive" -C "$tmp" --strip-components=3
[[ -x $tmp/bin/with-command-mesa && -f $tmp/lib/libvulkan_broadcom.so && -f $tmp/lib/dri/v3d_dri.so ]]
printf '%s\n' "$sum" >"$tmp/.archive-sha256"
chmod 0755 "$tmp"
if [[ $upgrade == true ]]; then
    python3 - "$tmp" "$dest" <<'PYEX'
import ctypes, os, sys
libc = ctypes.CDLL(None, use_errno=True)
exchange = libc.renameat2
exchange.argtypes = [ctypes.c_int, ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_uint]
if exchange(-100, os.fsencode(sys.argv[1]), -100, os.fsencode(sys.argv[2]), 2):
    code = ctypes.get_errno()
    raise OSError(code, os.strerror(code))
PYEX
    mv -T "$tmp" "$backup"
else
    mv -T "$tmp" "$dest"
fi

#!/bin/bash
set -euo pipefail
if [[ ${1:-} != --private ]]; then
    exec unshare --mount --propagation private bash "$0" --private "$@"
fi
shift
(( $# == 1 || $# == 2 )) || { echo "usage: $0 diagnostic-carrier.img [original-deckard-driver.tar.zst]" >&2; exit 2; }
carrier=$(realpath -e "$1"); previous=
if [[ $# == 2 ]]; then previous=$(realpath -e "$2"); fi
top=$(cd "$(dirname "$0")/../../.." && pwd)
d=$(mktemp -d)
mkdir -p "$d"/{carrier,root,base,desktop,media,dbase,upper,work,dupper,dwork}
cleanup() {
 for m in root/opt/commandos/omarchy/root root/run root/sys root/dev desktop/proc desktop/opt/command-os root/proc desktop dbase media root base carrier; do if mountpoint -q "$d/$m"; then umount "$d/$m"; fi; done
 rm -rf "$d"
}
trap cleanup EXIT
mount -o ro,noload,loop,offset=$((139264*512)) "$carrier" "$d/carrier"
img="$d/carrier/var/lib/command-os/dual-boot/Command.img"; mount -o ro,noload,loop,offset=$((532480*512)) "$img" "$d/base"
mount -t overlay overlay -o "lowerdir=$d/base,upperdir=$d/upper,workdir=$d/work" "$d/root"
mount -o ro,loop "$d/root/var/lib/command-os/omarchy/omarchy-root.sfs" "$d/media"
mount -t btrfs -o ro,loop,rescue=nologreplay,subvol=omarchy-root "$d/media/omarchy-root.img" "$d/dbase"
mount -t overlay overlay -o "lowerdir=$d/dbase,upperdir=$d/dupper,workdir=$d/dwork" "$d/desktop"
mount -t proc proc "$d/root/proc"; mount -t proc proc "$d/desktop/proc"
pkg="$top/artifacts/mesa/command-mesa-27.0.0-deckard-4e819fca-aarch64.tar.zst"
cd "$top"
if [[ -n $previous ]]; then
    original=6764cae9f35bf4e58682cd19975162160b69c553d8217d9a99caf3430e89cf9d
    printf '%s  %s\n' "$original" "$previous" | sha256sum -c -
    tar --zstd --no-same-owner -xf "$previous" -C "$d/root"
    printf '%s\n' "$original" >"$d/root/opt/command-os/mesa27/.archive-sha256"
fi
bash components/mesa/deckard-27/install-default.sh "$d/root" "$pkg"
bash components/mesa/deckard-27/install-default.sh "$d/root" "$pkg"
bash components/mesa/deckard-27/install-default.sh "$d/root" --installed
if [[ -n $previous ]]; then
    test "$(cat "$d/root/opt/command-os/mesa27-original-6764cae9/.archive-sha256")" = "$original"
    echo 'Verified atomic upgrade and retained previous driver identity'
fi
mkdir -p "$d/desktop/opt/command-os"; mount --bind "$d/root/opt/command-os" "$d/desktop/opt/command-os"
for target in root desktop; do
 r="$d/$target"; mkdir -p "$r/tmp"
 cat >"$r/tmp/check.py" <<'PY'
from pathlib import Path
import os,sys,ctypes,json
base=Path('/opt/command-os/graphics/current').resolve()
expected=sys.argv[1]
if expected=='27':expected_start='/opt/command-os/mesa27/'; assert str(base)==expected_start[:-1]
else: expected_start='/opt/command-os/pi-gpu/'; assert str(base)=='/opt/command-os/graphics/recovery'
p=Path(os.environ['VK_DRIVER_FILES']); icd=json.loads(p.read_text())['ICD']; name=Path(icd['library_path'])
vk=(name if name.is_absolute() else p.parent/name).resolve(strict=True)
assert str(vk).startswith(expected_start),vk
handles=[ctypes.CDLL(str(vk)),ctypes.CDLL('libEGL_mesa.so.0'),ctypes.CDLL('libGLX_mesa.so.0'),ctypes.CDLL('libgbm.so.1'),ctypes.CDLL(str(Path(os.environ['LIBGL_DRIVERS_PATH'])/'v3d_dri.so'))]
paths=[p.split()[-1] for p in Path('/proc/self/maps').read_text().splitlines() if '/' in p]
for key in ('libvulkan_broadcom.so','libEGL_mesa.so','libGLX_mesa.so','libgbm.so','libgallium-'):
 matches=sorted(set(p for p in paths if Path(p).name.startswith(key)))
 assert matches and all(p.startswith(expected_start) for p in matches),(key,matches)
print(expected, 'Vulkan EGL GLX GBM V3D', next(p for p in paths if 'libgallium-' in p))
PY
done
for release in 27 26.2.8 27; do
 chroot "$d/root" /usr/local/sbin/command-os-set-graphics "$release"
 for target in root desktop; do
     echo "$target default"
     chroot "$d/$target" /bin/sh -c '. /opt/command-os/graphics/env.sh; exec /usr/bin/python3 /tmp/check.py "$1"' sh "$release"
 done
done
chroot "$d/root" /usr/bin/bash -c 'test -r /opt/command-os/graphics/current/share/vulkan/icd.d/broadcom_icd.aarch64.json; /usr/local/bin/command-os-graphics --show; /usr/bin/ldconfig -p | grep -E "lib(EGL_mesa|gbm|vulkan_broadcom)\.so" | head -10'
chroot "$d/root" /usr/bin/env -i PATH=/usr/bin:/bin /usr/bin/python3 - <<'PY'
import ctypes
from pathlib import Path
libs=[ctypes.CDLL(n) for n in ('libEGL_mesa.so.0','libGLX_mesa.so.0','libgbm.so.1','libvulkan_broadcom.so')]
assert all(any('/opt/command-os/mesa27/' in l and k in l for l in Path('/proc/self/maps').read_text().splitlines()) for k in ('libEGL_mesa.so','libGLX_mesa.so','libgbm.so','libvulkan_broadcom.so'))
print('No-environment host loader defaults passed')
PY

# Exercise the installed desktop wrapper as a regular Valve user in its real mount namespace.
mkdir -p "$d/root/opt/commandos/omarchy/root"
mount --bind "$d/dbase" "$d/root/opt/commandos/omarchy/root"
for m in dev sys; do mount --bind "/$m" "$d/root/$m"; done
mount -t tmpfs tmpfs "$d/root/run"
uid=$(chroot "$d/root" id -u steamos); gid=$(chroot "$d/root" id -g steamos)
install -d -o "$uid" -g "$gid" -m 0700 "$d/root/run/user/$uid" "$d/root/tmp/graphics-test-home"
install -D -m 0644 "$d/desktop/tmp/check.py" "$d/root/usr/lib/command-os/omarchy/graphics-test.py"
for release in 27 26.2.8 27; do
    chroot "$d/root" /usr/local/sbin/command-os-set-graphics "$release"
    # Linux bars CLONE_NEWUSER under chroot. Give the installed wrapper a real
    # root in a disposable child mount namespace, as in a booted installation.
    unshare --mount --propagation private /bin/bash -eu -c '
        cd "$1"; shift
        mkdir -p .qa-previous-root
        pivot_root . .qa-previous-root
        umount -l /.qa-previous-root
        rmdir /.qa-previous-root
        exec "$@"
    ' _ "$d/root" /usr/bin/setpriv --reuid="$uid" --regid="$gid" --init-groups \
        /usr/bin/env -i PATH=/usr/local/bin:/usr/bin:/bin HOME=/tmp/graphics-test-home XDG_RUNTIME_DIR="/run/user/$uid" \
        /usr/bin/command-omarchy-session --run /usr/bin/python3 /mnt/command-omarchy/graphics-test.py "$release"
done
echo 'Installed Omarchy capsule and inherited worker driver selection passed'

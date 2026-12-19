#!/bin/bash
# Offline test for install.sh on an aarch64 Linux host (the Pi itself is fine; no GPU, no root).
#   bash test-install.sh ARCHIVE [WRONG-EXPAT-ARCHIVE]
# A stub chroot runs the selector inside the fake root, so nothing outside a temp directory changes.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); archive=$(realpath -e "$1"); bad=${2:+$(realpath -e "$2")}
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT; pass=0
r=$t/root; mkdir -p "$r/usr/lib" "$r/usr/local/sbin" "$r/opt/command-os/graphics" "$t/bin"
echo 'ID=steamos' >"$r/usr/lib/os-release"
cp -L /usr/lib/libexpat.so.1 "$r/usr/lib/libexpat.so.1" 2>/dev/null || cp -L /lib/aarch64-linux-gnu/libexpat.so.1 "$r/usr/lib/libexpat.so.1"
# The real selector, with its root-only check, fixed paths and ldconfig pointed into the fake root.
sed -e '/id -u/d' -e "s#/opt/command-os#$r/opt/command-os#g" -e 's#/usr/bin/ldconfig#true#' \
    "$here/../deckard-27/integration/command-os-set-graphics" >"$r/usr/local/sbin/command-os-set-graphics"; chmod +x "$r/usr/local/sbin/command-os-set-graphics"
printf '#!/bin/sh\nr=$1; shift; p=$1; shift; exec "$r$p" "$@"\n' >"$t/bin/chroot"; printf '#!/bin/sh\nexit 0\n' >"$t/bin/chown"; chmod +x "$t/bin/"*
export PATH=$t/bin:$PATH
ok(){ echo "ok $1"; pass=$((pass+1)); }
bash "$here/install.sh" "$r" "$archive" >/dev/null
[[ $(readlink "$r/opt/command-os/graphics/current") == "$r/opt/command-os/mesa-command" ]] && ok selected
[[ $(cat "$r/opt/command-os/mesa-command/.archive-sha256") == $(cut -d' ' -f1 "$here/receipts/archive.sha256") ]] && ok receipt
test -f "$r/opt/command-os/mesa-command/lib/libvulkan_broadcom.so" && ok unpacked
bash "$here/install.sh" "$r" "$archive" >/dev/null && [[ $(ls "$r/opt/command-os" | grep -c replaced) == 0 ]] && ok rerun-is-noop
cp "$archive" "$t/tampered.tar.zst"; printf x >>"$t/tampered.tar.zst"
! bash "$here/install.sh" "$r" "$t/tampered.tar.zst" 2>/dev/null && ok refuses-wrong-checksum
if [[ -n $bad ]]; then
    mkdir -p "$t/h/receipts"; cp "$here/install.sh" "$t/h/"; mkdir -p "$t/deckard-27"
    printf '%s  x\n' "$(sha256sum "$bad" | cut -d' ' -f1)" >"$t/h/receipts/archive.sha256"
    out=$(bash "$t/h/install.sh" "$r" "$bad" 2>&1) && false || { grep -q "lacks: XML_" <<<"$out" && ok refuses-newer-expat-build; }
    [[ $(readlink "$r/opt/command-os/graphics/current") == "$r/opt/command-os/mesa-command" ]] && ok selection-kept-after-refusal
fi
echo "pi5-default install tests: $pass passed"

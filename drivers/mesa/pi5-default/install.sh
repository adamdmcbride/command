#!/bin/bash
# Install the Pi 5 default graphics build (R-0665) as /opt/command-os/mesa-command on a mounted
# Command image and select it. Run after deckard-27/install-default.sh, which installs the
# selector, env.sh, mesa27 and the 26.2.8 recovery set. Both of those stay for rollback:
#   command-os-set-graphics 27     (or 26.2.8)
set -euo pipefail
(( $# == 2 )) || { echo "usage: $0 mounted-command-root command-mesa-27.0.0-pi5-next-*.tar.zst" >&2; exit 2; }
root=$(realpath "$1"); archive=$(realpath "$2"); here=$(cd "$(dirname "$0")" && pwd)
[[ $root != / ]] && grep -Eq '^ID="?steamos"?$' "$root/usr/lib/os-release" || { echo "Expected offline SteamOS root" >&2; exit 1; }
sum=$(cut -d' ' -f1 "$here/receipts/archive.sha256"); [[ $sum =~ ^[0-9a-f]{64}$ ]]
printf '%s  %s\n' "$sum" "$archive" | sha256sum -c - >/dev/null
parent="$root/opt/command-os"; dest="$parent/mesa-command"
test -x "$root/usr/local/sbin/command-os-set-graphics"
exec 8>"$parent/.mesa-install.lock"; flock 8
if [[ -f $dest/.archive-sha256 && $(cat "$dest/.archive-sha256") == "$sum" ]]; then
    chroot "$root" /usr/local/sbin/command-os-set-graphics command >/dev/null; exit 0
fi
tmp=$(mktemp -d "$parent/.mesa-command.XXXXXXXX"); trap 'rm -rf -- "$tmp"' EXIT
tar --zstd --no-same-owner -xf "$archive" -C "$tmp" --strip-components=4 ./opt/command-os/mesa-command
for f in lib/libvulkan_broadcom.so lib/libEGL_mesa.so.0 lib/dri/v3d_dri.so share/vulkan/icd.d/broadcom_icd.aarch64.json; do
    test -e "$tmp/$f" || { echo "Archive lacks $f" >&2; exit 1; }
done
# The r26 failure: a build linked against a newer expat than the image has. Every XML_ symbol
# the driver needs must be exported by the image's own libexpat.
expat=$(realpath -e "$root/usr/lib/libexpat.so.1")
need=$(for f in "$tmp"/lib/libgallium-*.so "$tmp"/lib/libvulkan_broadcom.so; do readelf --dyn-syms -W "$f" | awk '$7=="UND"{print $8}'; done | sed 's/@.*//' | grep '^XML_' | sort -u)
have=$(readelf --dyn-syms -W "$expat" | awk '$7!="UND"{print $8}' | sed 's/@.*//' | grep '^XML_' | sort -u)
missing=$(comm -23 <(printf '%s\n' "$need") <(printf '%s\n' "$have"))
[[ -z $missing ]] || { echo "Image libexpat lacks: $missing" >&2; exit 1; }
printf '%s\n' "$sum" >"$tmp/.archive-sha256"; chmod 0755 "$tmp"; chown -R 0:0 "$tmp"
if [[ -e $dest ]]; then mv -T "$dest" "$parent/mesa-command-replaced-$(date -u +%Y%m%d%H%M%S)"; fi
mv -T "$tmp" "$dest"; trap - EXIT
chroot "$root" /usr/local/sbin/command-os-set-graphics command

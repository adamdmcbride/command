#!/bin/bash
# Run a command in a private mount namespace whose /usr is Codex's SDK over the guest's
# /usr, as build.sh does, so kept build libraries find their own libdrm and libc.
#   in-sdk.sh CMD [ARG...]      (Lima guest only)
set -u
orig=/mnt/command-os/work/gl27-1216.6Rx9HcBx
s=$(mktemp -d /mnt/command-os/work/claude-gl46/sdkns.XXXXXX)
unshare -Urm --propagation private bash -c '
set -e; s=$1 orig=$2; shift 2
mount -t tmpfs -o size=64m tmpfs "$s"; mkdir "$s"/up "$s"/work "$s"/usr
mount -t overlay overlay -o "lowerdir=$orig/sdk/usr:/usr,upperdir=$s/up,workdir=$s/work" "$s/usr"
mount --bind "$s/usr" /usr
"$@"; rc=$?; exit $rc' in-sdk "$s" "$orig" "$@"
rc=$?; rmdir "$s"; exit $rc

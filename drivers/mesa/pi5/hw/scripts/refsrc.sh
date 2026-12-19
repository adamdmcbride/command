# Runs in the M5 guest. Builds a read-only reference source of the base stack
# (Command Mesa 5040b58efe + Pi5-next.patch) and saves the parts needed for the audit.
set -euo pipefail; umask 077
W=/mnt/command-os/work; orig=$W/gl27-1216.6Rx9HcBx; H=$W/claude-hw
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail
W=/mnt/command-os/work; orig=$W/gl27-1216.6Rx9HcBx; H=$W/claude-hw
t=$(mktemp -d); mount -t tmpfs -o size=2500m tmpfs "$t"; cd "$t"
tar --no-same-owner --zstd -xf "$orig/build4/parent.tar.zst" mesa-main
p=$orig/work; hdr=mesa-main/src/mesa/state_tracker/command_bc_shaders.h
rm "$hdr"
git -C mesa-main apply -R "$p/group.patch"; git -C mesa-main apply -R "$p/uniform.patch"
tac "$p/series.sha" | while read -r hash f; do git -C mesa-main apply -R "$p/$f"; done
git -C mesa-main diff --exit-code --stat HEAD; test -z "$(git -C mesa-main status --porcelain)"; echo CLEAN_BASE
git -C mesa-main apply --whitespace=error-all "$H/${PATCHFILE:-Pi5-next.patch}"; echo APPLIED
git -C mesa-main add -A >/dev/null; git -C mesa-main -c user.name=hw -c user.email=hw@local commit -qm base-stack
tar -C mesa-main -cf "$H/refsrc.tar" --exclude=.git src include meson.build meson.options
git -C mesa-main bundle create "$H/refsrc.bundle" HEAD -- >/dev/null 2>&1 || :
umount "$t"; echo DONE
IN

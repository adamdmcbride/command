#!/bin/bash
# M3: copy this lane's inputs to the M5 directory. With NAME, first write the
# uncommitted changes of the editing tree (TREE, a git repo of 5040b58efe +
# Pi5-next whose HEAD is the last exported patch) as patches/NAME.patch and add
# it to series, then commit the tree so the next patch stacks on it.
#   sync.sh [NAME]
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
TREE=${TREE:-$HOME/Developer/command-build/claude-vk14-ref/tree}
D=m5:Developer/command-build/command-os/work/claude-vk14
if [ -n "${1:-}" ]; then
  n=$1.patch
  git -C "$TREE" add -A >/dev/null
  git -C "$TREE" diff --cached > "$here/patches/$n"
  test -s "$here/patches/$n" || { echo "empty patch"; exit 1; }
  grep -qx "$n" "$here/series" || echo "$n" >> "$here/series"
  git -C "$TREE" -c user.name=vk14 -c user.email=vk14@localhost commit -qm "$n"
  echo "wrote $n ($(grep -c '^diff --git' "$here/patches/$n") files)"
fi
ssh m5 'mkdir -p ~/Developer/command-build/command-os/work/claude-vk14/{tools/shaders,patches}'
scp -q "$here/scripts/vk14.sh" "$here/scripts/run-m5.sh" "$here/scripts/shim.sh" "$here/series" "$D/"
scp -q "$here/../combined/scripts/tests.sh" "$here/../combined/next/Pi5-next.patch" "$D/"
scp -q "$here"/tools/*.c "$here"/tools/*.h "$here"/tools/*.py "$D/tools/"
scp -q "$here"/tools/shaders/* "$D/tools/shaders/"
if ls "$here"/patches/*.patch >/dev/null 2>&1; then scp -q "$here"/patches/*.patch "$D/patches/"; fi
echo synced

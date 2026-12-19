#!/bin/bash
# M5 guest: checks that the standards patches stack strictly on a clean Mesa 5040b58efe + Pi5-next.patch.
#   check-stack.sh patch1 [patch2 ...]   (paths relative to work/claude-standards)
set -euo pipefail
R=/mnt/command-os/work/claude-standards; t=$(mktemp -d /tmp/cstd-chk-XXXX)
git -C $R/src/mesa-main worktree add -q --detach $t 5040b58efe5f8b3894ef58aafa6b9ea67698f25f
trap 'git -C $R/src/mesa-main worktree remove --force $t' EXIT
cd $t; echo "d9fc6f7ad0c43cb73d40b1c1f02b77ec956f6275aae8eef49d86aafec4500cf0  $R/Pi5-next.patch" | sha256sum -c --quiet -
git apply --whitespace=error-all $R/Pi5-next.patch
for p in "$@"; do sha256sum $R/$p; git apply --check --whitespace=error-all $R/$p && git apply --whitespace=error-all $R/$p && echo "STACKS $p"; done

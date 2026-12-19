#!/bin/bash
# guest: split my mesa-main changes into cl.patch (unchanged) + es.patch (the rest)
set -euo pipefail
R=/mnt/command-os/work/claude-standards; S=$R/src/mesa-main; t=$(mktemp -d /tmp/cstd-split-XXXX)
git -C $S worktree add -q --detach $t HEAD; trap "git -C $S worktree remove --force $t" EXIT
cd $t; git apply $R/cl.patch; git add -A; git -c user.name=s -c user.email=s@l commit -qm cl
for f in $(cd $S && git diff --name-only; cd $S && git diff --name-only --cached); do cp $S/$f $t/$f; done
git add -N . ; git diff > $R/es.patch; git diff --stat | tail -1

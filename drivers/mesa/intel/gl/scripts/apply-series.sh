#!/bin/bash
# M5 guest: reset this lane's own Mesa copy to its base (3ec3217) and apply patches/series strictly.
# SERIES=file in patches/ (default series), e.g. series-novk for the with/without comparison.
# Entries are relative to patches/: ../shared = components/intel/mesa/shared, ../shared-nir =
# components/mesa/shared-nir (generic NIR patches shared with the Pi lanes), ../pi-opencl = the
# Pi OpenCL lane's generic rusticl/vtn patches (claude/pi5-opencl 5a5a690), synced beside lane/.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; M=$W/mesa; P=$W/lane/patches; SERIES=${SERIES:-series}
cd $M; git config user.email lane@local; git config user.name intel-gl; git reset -q --hard 3ec3217; git clean -qfd
while read -r p; do [ -n "$p" ] || continue
  if head -1 $P/$p | grep -q '^From '; then
    git am -q --whitespace=error-all $P/$p || { echo "APPLY_FAIL $p"; git am --abort; exit 1; }
  else  # plain diff (another lane's shared patch): apply and commit under its file name
    git apply --whitespace=error-all $P/$p || { echo "APPLY_FAIL $p"; exit 1; }
    git add -A && git commit -q -m "stacked: $(basename $p)"
  fi
  echo "applied $p $(sha256sum < $P/$p | cut -c1-12)"; done < $P/$SERIES
git log --oneline -12

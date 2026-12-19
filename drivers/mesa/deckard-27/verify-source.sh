#!/bin/bash
# Verify Valve's source package and optionally prove a mirror checkout matches every tracked file.
set -euo pipefail
(( $# >= 2 && $# <= 3 )) || { echo "usage: $0 Valve.src.tar.gz empty-work-directory [mirror-tree]" >&2; exit 2; }
archive=$(realpath "$1"); dir=$(realpath -m "$2"); rev=4e819fcaa252b5de6d726d714fe49602a6001f6a
printf '%s  %s\n' ac07c7bb0b320b45ca03ad92bc1f0c15e97052a511b437dc44cbd87824115d9b "$archive" | sha256sum -c -
mkdir "$dir"
tar -xzf "$archive" -C "$dir"
p="$dir/deckard-mesa-linux-aarch64"; repo="$p/mesa"
grep -Fq "commit=$rev" "$p/.SRCINFO"
test "$(git --git-dir="$repo" rev-parse "$rev^{tree}")" = d9c3bdd2347f44a74805cfab19c6afda6eb29154
test "$(git --git-dir="$repo" show "$rev:VERSION")" = '27.0.0-devel'
if [[ $# == 3 ]]; then
    tree=$(realpath "$3"); export GIT_INDEX_FILE="$dir/comparison-index"
    git --git-dir="$repo" --work-tree="$tree" read-tree "$rev"
    git --git-dir="$repo" --work-tree="$tree" diff --exit-code "$rev" --
fi
git --git-dir="$repo" show -s --format='%H %T %s' "$rev"

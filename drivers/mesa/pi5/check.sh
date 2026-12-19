#!/bin/bash
# Check the Pi 5 driver source against Command Mesa 5040b58efe.
# usage: check.sh <parent.tar.zst> [scratch-dir]
#   parent.tar.zst: Codex's base archive, sha256 9ad7efb3..., on the M5 at
#   ~/Developer/command-build/command-os/work/gl27-1216.6Rx9HcBx/build4/parent.tar.zst
# Needs zstd. Writes <scratch>/apply.tsv (patch, on base, on base+Pi5) and one VERDICT line.
# yes = applies, in = already contained (reverse applies), no = needs another base or stack.
set -euo pipefail
pi5=$(cd "$(dirname "$0")" && pwd)
tar=$(realpath "$1")
work=$(realpath "${2:-$(mktemp -d)}")
echo "9ad7efb3d70109c798cceaf46e38f5653ccfe7838a4400d0c7aa96fe0c44003c  $tar" | shasum -a 256 -c - >/dev/null
cd "$work"; rm -rf t; mkdir t; cd t
zstd -dc "$tar" | tar -xf -
cd mesa-main
# The archive holds 5040b58efe with an older stack applied on top; this copy is disposable.
git reset -q --hard HEAD; git clean -qfdx
test "$(git rev-parse HEAD)" = 5040b58efe5f8b3894ef58aafa6b9ea67698f25f
(cd "$pi5/base" && shasum -a 256 -c Pi5.sha >/dev/null)
git apply --check --whitespace=error-all "$pi5/base/Pi5.patch"
check() { git apply --check "$1" >/dev/null 2>&1 && echo yes || { git apply --check -R "$1" >/dev/null 2>&1 && echo in || echo no; }; }
list() { awk -F'\t' 'NR>1{print $1"/"$2}' "$pi5/pending/MANIFEST.tsv"; }
list | while read -r p; do printf '%s\t%s\n' "$p" "$(check "$pi5/pending/$p")"; done > "$work/base.tsv"
git apply --whitespace=error-all "$pi5/base/Pi5.patch"
shasum -a 256 -c --quiet "$pi5/base/content.sha"
list | while read -r p; do check "$pi5/pending/$p"; done > "$work/pi5.tsv"
paste "$work/base.tsv" "$work/pi5.tsv" > "$work/apply.tsv"; rm "$work/base.tsv" "$work/pi5.tsv"
git apply --reverse --check "$pi5/base/Pi5.patch"
cd "$work"; rm -rf t
echo "VERDICT Pi5.patch applies strictly and matches content.sha; pending on base: $(cut -f2 apply.tsv | sort | uniq -c | xargs); on base+Pi5: $(cut -f3 apply.tsv | sort | uniq -c | xargs)"

#!/bin/bash
# Runs in the M5 Lima guest as the normal user. Downloads the Debian trixie packages rusticl needs
# (Rust, bindgen, LLVM/Clang 19, libclc, SPIRV-LLVM-Translator) that the guest lacks and unpacks
# them into $D/root, a private sysroot. Changes nothing outside $D; no root needed.
set -euo pipefail
D=/mnt/command-os/work/claude-standards/cldeps
mkdir -p "$D/debs" "$D/root"; cd "$D/debs"
want="rustc libstd-rust-dev bindgen llvm-19 llvm-19-dev llvm-19-tools clang-19 libclang-19-dev libclang-cpp19-dev libclc-19 libclc-19-dev libllvmspirvlib19 libllvmspirvlib-19-dev libpolly-19-dev ocl-icd-opencl-dev opencl-c-headers opencl-clhpp-headers clinfo spirv-headers"
apt-cache depends --recurse --no-recommends --no-suggests --no-conflicts --no-breaks --no-replaces --no-enhances $want \
  | grep -E '^[a-z0-9]' | sort -u > all.txt
: > need.txt
while read -r p; do
  if ! dpkg-query -W -f='${Status}' "$p" 2>/dev/null | grep -q 'install ok installed'; then
    apt-cache show "$p" >/dev/null 2>&1 && echo "$p" >> need.txt
  fi
done < all.txt
echo "packages to fetch: $(wc -l < need.txt)"
for p in $(cat need.txt); do ls "$p"_*.deb >/dev/null 2>&1 || apt-get download -q "$p" 2>&1 | tail -1; done
# the shared mount cannot replace tar's mode-0 symlink placeholders: -P makes real symlinks at once
for f in *.deb; do dpkg-deb --fsys-tarfile "$f" | tar -x -P --skip-old-files -C "$D/root"; done
sha256sum *.deb > ../debs.sha
ls "$D/root/usr/bin" | grep -E 'rustc|bindgen|llvm-config|clang' | head
du -sh "$D/root"

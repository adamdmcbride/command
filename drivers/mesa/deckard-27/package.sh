#!/bin/bash
set -euo pipefail
(( $# == 3 )) || { echo "usage: $0 staged-root mesa-source output-directory" >&2; exit 2; }
stage=$(realpath "$1"); src=$(realpath "$2"); out=$(realpath -m "$3"); here=$(cd "$(dirname "$0")" && pwd)
prefix="$stage/opt/command-os/mesa27"; notice="$prefix/share/licenses/command-mesa"
[[ -f $prefix/lib/libvulkan_broadcom.so && -e $prefix/lib/dri/v3d_dri.so && -e $prefix/lib/dri/vc4_dri.so ]]
install -d "$notice" "$prefix/bin" "$out"
cp -a "$src/licenses/." "$notice/"
install -m 0644 "$src/docs/license.rst" "$notice/Mesa-license.rst"
install -m 0644 "$here/source.json" "$here/receipts/"{Valve.SRCINFO,Valve-package-LICENSE,Source-copyright.txt} "$notice/"
install -m 0644 "$here/patches/0001-select-native-drm-driver.patch" "$notice/"
install -m 0755 "$here/../with-command-mesa" "$prefix/bin/"
# Both the Valve root and the Omarchy release use another libdisplay-info ABI.
display_lib=/usr/lib/aarch64-linux-gnu
cp -a "$display_lib"/libdisplay-info.so.{2,0.2.0} "$prefix/lib/"
install -m 0644 /usr/share/doc/libdisplay-info2/copyright "$notice/libdisplay-info2-copyright"
dpkg-query -W libdisplay-info2 >"$notice/runtime-dependencies.tsv"
icd=$(find "$prefix/share/vulkan/icd.d" -name '*broadcom*.json' -print -quit)
python3 - "$icd" <<'PY'
import json,sys
from pathlib import Path
p=Path(sys.argv[1]); data=json.loads(p.read_text())
if Path(data['ICD']['library_path']).name != 'libvulkan_broadcom.so': raise ValueError('Unexpected Vulkan driver')
data['ICD']['library_path']='../../../lib/libvulkan_broadcom.so'
p.write_text(json.dumps(data,indent=2)+'\n')
PY
name=command-mesa-27.0.0-deckard-4e819fca-aarch64.tar.zst
tmp=$(mktemp -d "$out/.mesa27.XXXXXX"); trap 'rm -rf "$tmp"' EXIT
tar --sort=name --mtime=@1794598020 --owner=0 --group=0 --numeric-owner -C "$stage" -cf - opt/command-os/mesa27 | zstd -q -T2 -8 -o "$tmp/$name"
(cd "$tmp" && sha256sum "$name" >"$name.sha256")
mv "$tmp/$name" "$tmp/$name.sha256" "$out/"

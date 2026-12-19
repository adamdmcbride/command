#!/bin/bash
# Run on the Pi in ~/command-build/pi_driver/codex-v3dv after syncing this directory.
set -euo pipefail
cd "$(dirname "$0")"
revision=c61ea2a1a4e7012f7b7320be96a7859bc881a597
if [[ ! -d vkoverhead/.git ]]; then
    git init -q vkoverhead
    git -C vkoverhead fetch -q --depth=1 https://github.com/zmike/vkoverhead.git "$revision"
    git -C vkoverhead checkout -q --detach "$revision"
fi
test "$(git -C vkoverhead rev-parse HEAD)" = "$revision"
if [[ ! -f vkoverhead/build/build.ninja ]]; then
    nice -n 12 meson setup vkoverhead/build vkoverhead --buildtype=release
fi
nice -n 12 ninja -j2 -C vkoverhead/build vkoverhead
for binary in check-driver check-resource-index; do
    gcc -std=c11 -Wall -Wextra -Werror -O2 -Ivkoverhead "$binary.c" -l:libvulkan.so.1 -o "$binary.new"
    mv "$binary.new" "$binary"
done
glslangValidator -V check.vert -o check.vert.spv
glslangValidator -V check.frag -o check.frag.spv
glslangValidator -V --target-env vulkan1.2 check-bda.vert -o check-bda.vert.spv
glslangValidator -V uniform-index.comp -o uniform.spv
glslangValidator -V -DSHARED_INDEX uniform-index.comp -o shared.spv
if [[ ! -f validation/root/usr/share/vulkan/explicit_layer.d/VkLayer_khronos_validation.json ]]; then
    mkdir -p validation
    (
        cd validation
        apt-get download vulkan-validationlayers=1.4.309.0-1
        dpkg-deb -x vulkan-validationlayers_1.4.309.0-1_arm64.deb root
    )
fi
python3 - <<'PY'
import hashlib,json
from pathlib import Path
root=Path.cwd()
template=json.loads((Path.home()/"command-build/mesa-main2/share/vulkan/icd.d/broadcom_icd.cortex-a76.json").read_text())
for info in sorted(root.glob("*.sha256")):
    checksum, filename=info.read_text().strip().split()
    library=root/filename
    if library.suffix!=".so": continue
    with library.open("rb") as f: assert hashlib.file_digest(f,"sha256").hexdigest()==checksum, filename
    template["ICD"]["library_path"]=str(library)
    library.with_suffix(".json").write_text(json.dumps(template,indent=2)+"\n")
PY
if [[ -f ../codex-tile/tile.c ]]; then
    mkdir -p local-read-test
    cp ../codex-tile/tile.c local-read-test/tile.c
    patch -s -d local-read-test -p1 < dynamic-local-read.patch
    gcc -std=gnu11 -O2 -Ivkoverhead local-read-test/tile.c -l:libvulkan.so.1 -lm -o local-read-test/tile-dynamic
    for shader in scene.vert scene.frag local.frag sampled.frag; do
        ln -snf "../../codex-tile/$shader.spv" "local-read-test/$shader.spv"
    done
fi
echo PI_V3DV_PREPARED

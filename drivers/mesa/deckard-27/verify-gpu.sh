#!/bin/bash
# Run on the Raspberry Pi with Command OS booted. All outputs go to a new directory.
set -euo pipefail
(( $# >= 2 && $# <= 3 )) || { echo "usage: $0 new-results-dir default|27|26.2.8 [tile-payload-directory]" >&2; exit 2; }
out=$(realpath -m "$1"); mode=$2; payload=
[[ $# != 3 ]] || payload=$(realpath -e "$3")
tests=$(cd "$(dirname "$0")/../tests" && pwd)
gfx=/usr/local/bin/command-os-graphics
opts=()
case "$mode" in
    default) active=$("$gfx" --show) ;;
    27) active=/opt/command-os/mesa27; opts=(--driver 27) ;;
    26.2.8) active=/opt/command-os/graphics/recovery; opts=(--driver 26.2.8) ;;
    *) exit 2 ;;
esac
case "$active" in
    /opt/command-os/mesa27)
        export COMMAND_MESA_VERIFY_VERSION=27.0.0-devel COMMAND_MESA_VERIFY_PREFIX=/opt/command-os/mesa27/
        ;;
    /opt/command-os/graphics/recovery)
        export COMMAND_MESA_VERIFY_VERSION=26.2.8 COMMAND_MESA_VERIFY_PREFIX=/opt/command-os/pi-gpu/
        ;;
    *) echo "Unknown selected prefix $active" >&2; exit 1 ;;
esac
mkdir -m 0700 "$out"; cd "$out"
"$gfx" "${opts[@]}" -- python3 "$tests/vulkan-identity.py" >vulkan-identity.json
"$gfx" "${opts[@]}" -- python3 "$tests/gles-pixels.py" >gles-pixels.json
if [[ -n $payload ]]; then
    cp "$payload/"{local.frag,sampled.frag,scene.frag,scene.vert}.spv .
    "$gfx" "${opts[@]}" -- "$payload/tile" 64 64 unorm 1 1 >tile.log 2>&1
    python3 "$tests/check-tile.py" "$out" >vulkan-pixels.json
fi
cat vulkan-identity.json gles-pixels.json
[[ -z $payload ]] || cat vulkan-pixels.json

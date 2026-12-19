#!/usr/bin/env bash
# Builds and runs handoff.mm. MVK: the folder of MoltenVK.xcframework. VKH: the Vulkan headers.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${OUT:-$here/../../../sim/build-dispatcher.nosync/handoff}
mkdir -p "$(dirname "$out")"
lib=$(find "$MVK" -path "*macos*" -name libMoltenVK.a | head -1)
clang++ -std=c++20 -O2 -fobjc-arc -DVK_ENABLE_BETA_EXTENSIONS -I"$VKH" "$here/handoff.mm" "$lib" -o "$out" -framework Foundation -framework Metal -framework QuartzCore -framework IOSurface -framework IOKit -framework AppKit -framework CoreGraphics -framework CoreFoundation
[ "${1:-}" = build ] || "$out"

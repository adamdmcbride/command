#!/bin/bash
# Check the macOS preview boundary using the real Studio policies.
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d "${TMPDIR:-/tmp}/kit.XXXXXXXX")
work=$(cd "$work" && pwd -P)
trap 'rm -rf "$work"' EXIT
app="$work/Studio.app"
contents="$app/Contents"
res="$contents/Resources"
frameworks="$contents/Frameworks"
mkdir -p "$work/project" "$work/cache" "$res/vulkan/icd.d" "$frameworks"
policy=$(cat src/tools/shut_in.sb src/tools/mesa.sb)
check() {
    sandbox-exec -D PROGRAM=/bin/cat -D FOLDER=/bin -D PROJECT="$work/project" \
        -D CACHE="$work/cache" -D APP="$app" -D CONTENTS="$contents" \
        -p "$policy" /bin/cat "$1"
}
for file in "$contents/Info.plist" "$res/command-graphics.json" \
    "$res/vulkan/icd.d/kosmic.json" "$frameworks/libvulkan.1.dylib" \
    "$frameworks/libvulkan_kosmickrisp.dylib"; do
    echo readable >"$file"
    test "$(check "$file")" = readable
done
for file in "$work/other" "$app/other" "$res/other" "$frameworks/other"; do
    echo private >"$file"
    if check "$file" 2>/dev/null; then echo "Unexpected read of $file" >&2; exit 1; fi
done
echo "App-local graphics files readable and unrelated files denied"

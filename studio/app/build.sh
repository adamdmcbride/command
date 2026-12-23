#!/bin/bash
# The studio as a Mac app, dist/Command Engine Studio.app: ces, and its window (this folder) in one pack.
set -euo pipefail
cd "$(dirname "$0")/.."
NAME="Command Engine Studio"
verify_source() {
  if [[ -n "${STUDIO_SOURCE_MANIFEST:-}" ]]; then
    python3 -B ../scripts/verify-studio-release.py --manifest "$STUDIO_SOURCE_MANIFEST" "$@"
  else
    python3 -B ../scripts/verify-studio-release.py "$@"
  fi
}
verify_source
CES="$(../scripts/godot-bin.sh)"
[[ "$CES" == /*.app/Contents/MacOS/* ]] || { echo "A signed Studio app with its Mesa kit is required." >&2; exit 1; }
codesign --verify --strict --deep "${CES%/Contents/MacOS/*}"
DEST="${STUDIO_APP_OUT:-$PWD/dist}/$NAME.app"
[[ ! -e "$DEST" && ! -L "$DEST" ]] || { echo "Choose a fresh STUDIO_APP_OUT. Preserving $DEST" >&2; exit 1; }
unset COMMAND_ENGINE
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir "$T/window" && cp app/{project.godot,main.tscn,main.gd,release.gd} "$T/window/"
"$CES" build "{\"project\":\"$T/window\"}" | tee "$T/told" | tail -3
! grep -qE '"problems": *\[ *"' "$T/told" || exit 1
# Preserve the exporter's verified runtime siblings and app-local Mesa files.
APP="$T/window/build/$NAME.app"
C="$APP/Contents"
test -x "$C/MacOS/$NAME"
for item in Frameworks/libvulkan.1.dylib Frameworks/libvulkan_kosmickrisp.dylib \
    Resources/vulkan/icd.d/kosmic.json Resources/command-graphics.json Resources/command-graphics-notices.txt; do
    test -s "$C/$item" || { echo "Incomplete Studio graphics kit ($item)" >&2; exit 1; }
done
cp -R addons "$C/Resources/addons"
mv "$C/Resources/$NAME.pck" "$C/Resources/studio.pck"
# Copy optional local tools into the fresh bundle. Never run them or modify their originals.
MAKERS=${COMMAND_MAKERS:-${COMMAND_STUDIO_HOME:-"$HOME/Library/Application Support/CommandAssetStudio"}}
mkdir "$C/Resources/makers"
copy_maker() {
  local src=$1 name=$2 dst="$C/Resources/makers/$2"
  if [[ ! -e "$src" && ! -L "$src" ]]; then
    echo "Optional local tool absent: $name" >&2
    return 0
  fi
  if [[ ! -f "$src" || ! -r "$src" || ! -s "$src" || ( "$name" != mlx.metallib && ! -x "$src" ) ]]; then
    echo "Invalid local tool: $src" >&2
    return 1
  fi
  cp -L "$src" "$dst"
  if [[ "$name" != mlx.metallib ]]; then
    # Ad hoc signing alone also accepts arbitrary data files.
    [[ "$(/usr/bin/file -b "$dst")" == *Mach-O*executable* ]] || { echo "Expected a Mac executable: $src" >&2; return 1; }
    codesign -f -s - "$dst"
    codesign --verify --strict "$dst"
  fi
}
copy_maker "$MAKERS/envs/hunyuan/bin/hy3d" hy3d
copy_maker "$MAKERS/envs/hunyuan/bin/mlx.metallib" mlx.metallib
copy_maker "$MAKERS/envs/apple/bin/command-apple-ai" command-apple-ai
copy_maker "$(type -P uv || echo "$HOME/.local/bin/uv")" uv
cp app/icon.icns LICENSE THIRD_PARTY.md "$C/Resources/"
cat > "$C/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>$NAME</string>
<key>CFBundleName</key><string>$NAME</string>
<key>CFBundleIdentifier</key><string>studio.command-engine</string>
<key>CFBundleIconFile</key><string>icon</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>0.5.2</string>
<key>CFBundleVersion</key><string>502</string>
<key>LSMinimumSystemVersion</key><string>27.2</string>
<key>NSHighResolutionCapable</key><true/>
<key>LSApplicationCategoryType</key><string>public.app-category.developer-tools</string>
</dict></plist>
PLIST
codesign -f -s - "$APP"
codesign --verify --strict --deep "$APP"
verify_source --app "$APP"
mkdir -p "$(dirname "$DEST")"
mkdir "$DEST"
ditto "$APP" "$DEST"
codesign --verify --strict --deep "$DEST"
du -sh "$DEST"

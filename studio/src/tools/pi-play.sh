#!/bin/sh
set -eu
cd "$(dirname "$0")"
fail() { echo "ERROR: Pi 5 requires Mesa V3DV Vulkan on V3D 7.1. $*" >&2; exit 1; }

# Keep engine switches out of game arguments. pi_check uses this exact diagnostic set.
case "${1:-}" in
    --disable-vsync)
        [ "$#" = 4 ] && [ "$2" = --print-fps ] && [ "$3" = --report-slow-frames ] && [ "$4" = 20 ] ||
            fail "Invalid benchmark flags."
        ;;
    --) ;;
    -*) fail "Put game arguments after --. Run the binary directly for developer diagnostics." ;;
    *) set -- -- "$@" ;;
esac

command -v vulkaninfo >/dev/null || fail "Install vulkan-tools to verify the GPU."
summary=$(LC_ALL=C vulkaninfo --summary) || fail "vulkaninfo failed. Check the Broadcom ICD."
# Refuse ambiguous device lists. A software device can otherwise be chosen by the game.
identity=$(printf '%s\n' "$summary" | awk '
    { sub(/^[ \t]+/, ""); sub(/[ \t]+$/, "") }
    /^deviceName[ \t]*=/ { devices++; device=$0 }
    /^vendorID[ \t]*=/ { vendors++; vendor=$0 }
    /^driverName[ \t]*=/ { drivers++; driver=$0 }
    /^driverInfo[ \t]*=/ { versions++; version=$0 }
    /^(driverUUID|deviceUUID|pipelineCacheUUID|driverVersion|apiVersion)[ \t]*=/ { print }
    END {
        if (devices != 1 || vendors != 1 || drivers != 1 || versions != 1 ||
            device !~ /^deviceName[ \t]*=[ \t]*V3D 7[.]1([.][0-9]+)*$/ ||
            vendor !~ /^vendorID[ \t]*=[ \t]*0x0*14[eE]4$/ ||
            driver !~ /^driverName[ \t]*=[ \t]*V3DV Mesa$/ ||
            version !~ /^driverInfo[ \t]*=[ \t]*Mesa [0-9]/) exit 1
        print device; print vendor; print driver; print version
    }') || fail "Select only the Broadcom ICD with VK_DRIVER_FILES and check vulkaninfo --summary."

# Select the Pi shader path only after confirming the adapter and driver.
export COMMAND_SHADER_TIER=pi5

# Never remove or replace the caller's cache directory. Share only exact driver matches.
digest=$(printf '%s\n' "@METHOD@" "$COMMAND_SHADER_TIER" "$identity" | sha256sum) || fail "Cannot hash driver identity."
key=${digest%% *}
root=${MESA_SHADER_CACHE_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/command-game-@GAME@}
cache="$root/$key"
if [ ! -d "$cache" ]; then
    mkdir -p "$cache"
    if [ -d "mesa-cache/$key" ]; then cp -R "mesa-cache/$key/." "$cache/"; fi
fi
echo "Pi Vulkan @METHOD@ cache=$key"
export MESA_SHADER_CACHE_DIR="$cache"
exec "./@GAME@" --rendering-driver vulkan --rendering-method @METHOD@ "$@"

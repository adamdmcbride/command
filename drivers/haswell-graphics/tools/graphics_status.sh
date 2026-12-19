#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause
# Read-only diagnostic for the Intel Haswell test machine. Never loads a driver.
set -eu
export LC_ALL=C
host=/System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/Resources/WindowServer
manifest=/System/Library/CoreServices/OpenCore-Legacy-Patcher.plist
bundle=/System/Library/Extensions/AppleIntelHD5000GraphicsMTLDriver.bundle
image=$bundle/Contents/MacOS/AppleIntelHD5000GraphicsMTLDriver
printf 'macOS %s (%s)\n' "$(/usr/bin/sw_vers -productVersion)" "$(/usr/bin/sw_vers -buildVersion)"
if test -r "$manifest"; then
    /usr/bin/plutil -p "$manifest" | /usr/bin/awk '/"OpenCore Legacy Patcher" =>|"PatcherSupportPkg" =>|"AppleIntelHD5000GraphicsMTLDriver.bundle" =>/ {print}'
fi
for object in "$host" "$bundle"; do
    if test -e "$object"; then
        if fields=$(/usr/bin/codesign --display --verbose=4 "$object" 2>&1); then
            printf '%s\n' "$fields" | /usr/bin/awk '/^(Identifier=|CodeDirectory |Authority=|Signature=|TeamIdentifier=)/'
        else
            printf 'Metadata unavailable for %s\n' "${object##*/}"
        fi
    fi
done
for provider in IntelAccelerator NMXAccel; do
    /usr/sbin/ioreg -r -c "$provider" -d 1 | /usr/bin/awk -v name="$provider" '
        /registered, matched, active/ {print "Active service",name}
        /"MetalPluginName" = |"HaswellPanelBound" = |"HaswellWindowServerType0Result" = |"HaswellRestrictedProbe" = / {print}'
done
pid=$(/usr/bin/pgrep -x WindowServer || true)
case "$pid" in
    ''|*[!0-9]*) echo 'No unique WindowServer process. Mapping check inconclusive.'; exit 3;;
esac
if ! files=$(/usr/sbin/lsof -nP -a -p "$pid" -d txt -Fn 2>/dev/null); then
    echo 'WindowServer mapping information unavailable. No conclusion about the provider.'
    exit 3
fi
if test "$pid" != "$(/usr/bin/pgrep -x WindowServer || true)"; then
    echo 'WindowServer changed during inspection. Retry after startup settles.'
    exit 3
fi
if ! printf '%s\n' "$files" | /usr/bin/grep -Fxq "n$host"; then
    echo 'Could not confirm the WindowServer main image. Mapping check inconclusive.'
    exit 3
fi
printf 'WindowServer PID %s\n' "$pid"
printf '%s\n' "$files" | /usr/bin/awk -v iris="n$image" '
    $0 == iris {print "Mapped Intel Haswell Metal plug-in"; n++}
    /^n.*\/XeGfxMTLDriver\.bundle\/Contents\/MacOS\/XeGfxMTLDriver$/ {print "Mapped XeGfx Metal plug-in"; n++}
    /^n.*\/NVMTLDriver\.bundle\/Contents\/MacOS\/NVMTLDriver$/ {print "Mapped NVMTL Metal plug-in"; n++}
    END {if (!n) print "No known plug-in name observed. Other providers are possible."}'
echo 'A mapping alone does not prove GPU submissions or frame presentation.'

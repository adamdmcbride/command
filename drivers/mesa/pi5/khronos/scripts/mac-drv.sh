#!/bin/bash
# MacBook: run <cmd> on the Intel lanes' installed driver kit (HasVK + Crocus/EGL) instead of whatever
# env.sh resolves to. MACKIT names the kit dir under ~/.local/share/command-os/iris (default: the installed
# one, mesa27-7fb148e3-native-v). Prints "MACKIT <name>" on stderr. Usage: mac-drv.sh <cmd...>
D=$HOME/.local/share/command-os/iris/${MACKIT:-mesa27-7fb148e3-native-v}
[ -f $D/hasvk.json ] || { echo "no kit $D" >&2; exit 2; }
export VK_DRIVER_FILES=$D/hasvk.json VK_ICD_FILENAMES=$D/hasvk.json
[ -f $D/egl.json ] && export __EGL_VENDOR_LIBRARY_FILENAMES=$D/egl.json
export LD_LIBRARY_PATH=$D/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} LIBGL_DRIVERS_PATH=$D/lib64/dri EGL_PLATFORM=surfaceless
unset DISPLAY WAYLAND_DISPLAY
# MACVK=<dir with icd.json> (e.g. the Intel Vulkan lane's ~/claude-intel-vk/latest): Vulkan from that build,
# its lib dir (~/claude-intel-vk/lib) first in LD_LIBRARY_PATH; GL/EGL stay on the kit above.
if [ -n "${MACVK:-}" ]; then V=$(readlink -f $MACVK); export VK_DRIVER_FILES=$V/icd.json VK_ICD_FILENAMES=$V/icd.json
  export LD_LIBRARY_PATH=${MACVK_LIB:-$HOME/claude-intel-vk/lib}:$LD_LIBRARY_PATH; echo "MACVK ${V##*/}" >&2; fi
echo "MACKIT ${D##*/}" >&2
exec "$@"

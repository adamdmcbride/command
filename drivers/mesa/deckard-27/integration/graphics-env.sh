# Select the Command Broadcom provider for login shells, Steam and Omarchy.
case ${COMMAND_OS_GRAPHICS_DRIVER:-default} in
    default) _cmd_graphics=/opt/command-os/graphics/current ;;
    27|27.0.0-devel) _cmd_graphics=/opt/command-os/mesa27 ;;
    command) _cmd_graphics=/opt/command-os/mesa-command ;;
    26.2.8) _cmd_graphics=/opt/command-os/graphics/recovery ;;
    *) printf '%s\n' 'Unknown COMMAND_OS_GRAPHICS_DRIVER. Choose default, command, 27 or 26.2.8.' >&2; return 1 ;;
esac
if [ ! -r "$_cmd_graphics/share/vulkan/icd.d/broadcom_icd.aarch64.json" ]; then
    printf '%s\n' "Incomplete Command graphics prefix: $_cmd_graphics" >&2
    return 1
fi
# Retain application libraries while removing a previous Command selection.
_cmd_libs=
_cmd_rest=${LD_LIBRARY_PATH:-}
while [ -n "$_cmd_rest" ]; do
    _cmd_item=${_cmd_rest%%:*}
    case $_cmd_rest in *:*) _cmd_rest=${_cmd_rest#*:} ;; *) _cmd_rest= ;; esac
    case $_cmd_item in ''|/opt/command-os/graphics/current/lib|/opt/command-os/graphics/recovery/lib|/opt/command-os/mesa27/lib|/opt/command-os/mesa-command/lib|/usr/local/lib/command-os/pi-client-libs) continue ;; esac
    _cmd_libs=${_cmd_libs:+$_cmd_libs:}$_cmd_item
done
export LD_LIBRARY_PATH="$_cmd_graphics/lib${_cmd_libs:+:$_cmd_libs}"
export LIBGL_DRIVERS_PATH="$_cmd_graphics/lib/dri"
export GBM_BACKENDS_PATH="$_cmd_graphics/lib/gbm"
export __EGL_VENDOR_LIBRARY_FILENAMES="$_cmd_graphics/share/glvnd/egl_vendor.d/50_mesa.json"
export __GLX_VENDOR_LIBRARY_NAME=mesa
export VK_DRIVER_FILES="$_cmd_graphics/share/vulkan/icd.d/broadcom_icd.aarch64.json"
export VK_ICD_FILENAMES="$VK_DRIVER_FILES"
unset COMMAND_MESA_GRAPH_CAPS
_cmd_caps="$_cmd_graphics/share/command/mesa/caps.graph"
if [ -f "$_cmd_caps" ] && [ ! -L "$_cmd_caps" ] && [ -r "$_cmd_caps" ]; then
    export COMMAND_MESA_GRAPH_CAPS="$_cmd_caps"
fi
unset _cmd_caps
unset _cmd_graphics _cmd_libs _cmd_rest _cmd_item

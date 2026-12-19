#!/bin/bash
# Source with a driver name: stock | cf | <absolute install dir laid out like native-cf>.
# Sets every variable explicitly, because systemd --user units inherit the CF profile.
drv_env() {
  # <driver>[@VAR=value[@VAR=value...]] adds environment settings, e.g. cf@INTEL_SIMD_DEBUG=fs8,fs16
  local d=${1%%@*} extra= kv
  [ "$1" != "$d" ] && extra=${1#*@}
  unset LD_LIBRARY_PATH LIBGL_DRIVERS_PATH GBM_BACKENDS_PATH __EGL_VENDOR_LIBRARY_FILENAMES VK_DRIVER_FILES VK_ICD_FILENAMES
  export __GLX_VENDOR_LIBRARY_NAME=mesa   # session (WAYLAND_DISPLAY, XDG_RUNTIME_DIR) comes from desk-env.sh
  case $d in
    # stock: /usr Mesa (26.1.2 here; it has no crocus, so GL falls back to llvmpipe)
    stock) export __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/50_mesa.json ;;
    # optg: the Mesa 26.3.2 the compositor runs (/opt/command-os/graphics), read only
    optg) local o=/opt/command-os/graphics
      export LD_LIBRARY_PATH=$o/lib LIBGL_DRIVERS_PATH=$o/lib/dri GBM_BACKENDS_PATH=$o/lib/gbm \
        __EGL_VENDOR_LIBRARY_FILENAMES=$o/share/glvnd/egl_vendor.d/50_mesa.json \
        VK_DRIVER_FILES=$o/share/vulkan/icd.d/intel_hasvk_icd.json VK_ICD_FILENAMES=$o/share/vulkan/icd.d/intel_hasvk_icd.json ;;
    cf) d=$HOME/.local/share/command-os/iris/mesa27-7fb148e3-native-cf ;&
    /*) export LD_LIBRARY_PATH=$d/lib64 LIBGL_DRIVERS_PATH=$d/lib64/dri GBM_BACKENDS_PATH=$d/lib64/gbm \
          __EGL_VENDOR_LIBRARY_FILENAMES=$d/egl.json VK_DRIVER_FILES=$d/hasvk.json VK_ICD_FILENAMES=$d/hasvk.json ;;
    *) echo "drv_env: unknown $d" >&2; return 1 ;;
  esac
  local IFS=@; for kv in $extra; do export "$kv"; done
}

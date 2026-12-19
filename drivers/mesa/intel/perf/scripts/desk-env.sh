# desk-env.sh (sourced): the live desktop session on the MacBook's screen (R-0684, R-0685).
# Reads WAYLAND_DISPLAY / XDG_RUNTIME_DIR from the running compositor's own environment, so runs follow the
# switch from Hyprland to KDE by themselves. Sets DESK (hyprland|kde) for keys and result labels.
desk_env() {
  local p n c w= r=
  for n in plasmashell kwin_wayland Hyprland; do p=$(pgrep -u "$(id -u)" -x $n | head -1); [ -n "$p" ] && break; done
  [ -n "$p" ] || { echo "DESK_FAIL no compositor"; return 1; }
  case $n in Hyprland) DESK=hyprland ;; *) DESK=kde ;; esac
  for c in $p $(pgrep -P $p); do
    w=$(tr '\0' '\n' < /proc/$c/environ 2>/dev/null | sed -n 's/^WAYLAND_DISPLAY=//p' | head -1); [ -n "$w" ] && { r=$(tr '\0' '\n' < /proc/$c/environ | sed -n 's/^XDG_RUNTIME_DIR=//p' | head -1); break; }
  done
  [ -n "$w" ] || { echo "DESK_FAIL no WAYLAND_DISPLAY under $n"; return 1; }
  export WAYLAND_DISPLAY=$w XDG_RUNTIME_DIR=${r:-/run/user/$(id -u)} DESK; unset DISPLAY
  # The desktop's own ("system") graphics driver settings, for Gamescope's compositor: env -i style list.
  SYS_GFX=(); local v; for v in LD_LIBRARY_PATH LIBGL_DRIVERS_PATH GBM_BACKENDS_PATH __EGL_VENDOR_LIBRARY_FILENAMES VK_DRIVER_FILES VK_ICD_FILENAMES; do
    local x; x=$(tr '\0' '\n' < /proc/$p/environ 2>/dev/null | sed -n "s/^$v=//p" | head -1); [ -n "$x" ] && SYS_GFX+=("$v=$x"); done
}

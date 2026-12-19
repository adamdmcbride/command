# Sourced by the Pi test scripts. Runs a command with the lane's private Vulkan
# kit and a throwaway HOME, under its own timeout (always with -k 10).
D=$HOME/claude-vkvideo/av1gpu
K=$HOME/claude-vkvideo/kit-v31s
kit() {  # kit SECONDS cmd...
  local secs=$1; shift
  env HOME="$D/home" VK_DRIVER_FILES="$K/icd.json" VK_ICD_FILENAMES="$K/icd.json" LD_LIBRARY_PATH="$K" \
    timeout -k 10 "$secs" "$@"
}
temp_c() { echo $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 )); }
resets() { dmesg | grep -c "Resetting GPU for hang"; }
# Plays a raw YUV file in a window on the KDE session (R-0684), capped at 120 s.
play_yuv() {  # play_yuv file W H pixfmt [fps]
  [ -n "${WAYLAND_DISPLAY:-}" ] || return 0
  SDL_VIDEODRIVER=wayland timeout -k 10 120 ffplay -loglevel error -autoexit -window_title "av1gpu: $(basename "$1")" \
    -f rawvideo -pixel_format "$4" -video_size "${2}x${3}" -framerate "${5:-24}" "$1" || true
}

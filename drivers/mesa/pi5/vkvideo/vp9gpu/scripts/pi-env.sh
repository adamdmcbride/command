# Sourced by the vp9gpu Pi scripts. Runs a command with the lane's private
# Vulkan kit (v3dv) and a throwaway HOME, under its own timeout (-k 10).
D=$HOME/claude-vkvideo/vp9gpu
K=${VP9GPU_KIT:-$HOME/claude-vkvideo/kit-v31s}
kit() {  # kit SECONDS cmd...
  local secs=$1; shift
  mkdir -p "$D/home"
  env HOME="$D/home" VK_DRIVER_FILES="$K/icd.json" VK_ICD_FILENAMES="$K/icd.json" LD_LIBRARY_PATH="$K" \
    timeout -k 10 "$secs" "$@"
}
temp_c() { echo $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 )); }
resets() { dmesg | grep -c "Resetting GPU for hang"; }
fan() { echo "$(cat /sys/class/thermal/cooling_device0/cur_state 2>/dev/null)/$(cat /sys/class/thermal/cooling_device0/max_state 2>/dev/null)"; }

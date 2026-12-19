# Pi: source me. Driver selection for every lane run (private copies only, nothing installed).
#  KIT=next (default): the combined Pi5-next prefix.
#  KIT=lane: the newest Vulkan lane kit (~/claude-vk14/v*, read only) and the newest GL lane kit
#            (~/claude-gl46/kit-*, read only), picked by modification time at source time.
# Exports KHR_KIT (e.g. "next" or "vk=v62 gl=kit-g48p") so each result can name the driver it ran on.
E=$HOME/claude-khronos/env
export MESA_PREFIX=${MESA_PREFIX:-/home/steamos/claude-combined/prefix-next/root/opt/command-os/mesa-command}
export EGL_PLATFORM=surfaceless
if [ "${KIT:-next}" = lane ]; then
  VKK=$(ls -dt $HOME/claude-vk14/v*/ | while read d; do [ -f $d/icd.json ] && { echo ${d%/}; break; }; done)
  GLK=$(ls -dt $HOME/claude-gl46/kit-*/ | while read d; do [ -f $d/libEGL_mesa.so.0 ] && { echo ${d%/}; break; }; done)
  printf '{ "file_format_version": "1.0.0", "ICD": { "library_path": "%s/libEGL_mesa.so.0" } }\n' $GLK > $E/50_mesa_lane.json
  export VK_DRIVER_FILES=$VKK/icd.json VK_ICD_FILENAMES=$VKK/icd.json __EGL_VENDOR_LIBRARY_FILENAMES=$E/50_mesa_lane.json
  export LIBGL_DRIVERS_PATH=$GLK GBM_BACKENDS_PATH=$GLK
  export LD_LIBRARY_PATH=$GLK:$HOME/claude-khronos/inst/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
  export KHR_KIT="vk=${VKK##*/} gl=${GLK##*/}"
else
  export VK_DRIVER_FILES=$E/broadcom_icd.json VK_ICD_FILENAMES=$E/broadcom_icd.json __EGL_VENDOR_LIBRARY_FILENAMES=$E/50_mesa.json
  export LIBGL_DRIVERS_PATH=$MESA_PREFIX/lib/dri GBM_BACKENDS_PATH=$MESA_PREFIX/lib/gbm
  export LD_LIBRARY_PATH=$MESA_PREFIX/lib:$HOME/claude-khronos/inst/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
  export KHR_KIT=next
fi

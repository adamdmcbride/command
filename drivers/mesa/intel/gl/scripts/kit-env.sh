# source on the Mac: point GL/EGL/GBM (and OpenCL/VA once built) at a private kit.  KIT=dir
K=${KIT:-$HOME/claude-intel-gl/kit}
export LD_LIBRARY_PATH=$K/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
export LIBGL_DRIVERS_PATH=$K/lib/dri GBM_BACKENDS_PATH=$K/lib/gbm
export __EGL_VENDOR_LIBRARY_FILENAMES=$K/share/glvnd/egl_vendor.d/50_mesa.json __GLX_VENDOR_LIBRARY_NAME=mesa
[ -d $K/etc/OpenCL/vendors ] && export OCL_ICD_VENDORS=$K/etc/OpenCL/vendors
[ -d $K/lib/va ] && export LIBVA_DRIVERS_PATH=$K/lib/va LIBVA_DRIVER_NAME=${LIBVA_DRIVER_NAME:-i965}
export MESA_SHADER_CACHE_DIR=$HOME/claude-intel-gl/cache XDG_CACHE_HOME=$HOME/claude-intel-gl/cache

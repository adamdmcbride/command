#!/bin/bash
# Mac (inside mac-gpu.sh): raw capability dump of one GL kit, one CL kit and one VA kit, for
# caps-<kit>.graph (scripts/caps2graph.py on the M3).  GLKIT=dir CLKIT=dir VAKIT=dir caps-dump.sh OUT
set -u
OUT=$1; G=${GLKIT:?}; C=${CLKIT:?}; V=${VAKIT:?}
export HOME=$HOME/claude-intel-gl/home MESA_SHADER_CACHE_DISABLE=true
{
echo "== EGL surfaceless"; KIT=$G bash -c '. /home/deck/claude-intel-gl/scripts/kit-env.sh; eglinfo -p surfaceless' 2>&1
for a in glcore glcompat gles3; do
  echo "== limits $a"; KIT=$G bash -c '. /home/deck/claude-intel-gl/scripts/kit-env.sh; eglinfo -l -a '$a' -p surfaceless' 2>&1 | sed -n '/limits:/,$p'
done
echo "== clinfo"; KIT=$C RUSTICL_FEATURES=fp64 RUSTICL_ENABLE=crocus OCL_ICD_VENDORS=$C/etc/OpenCL/vendors \
  bash -c '. /home/deck/claude-intel-gl/scripts/kit-env.sh; export OCL_ICD_VENDORS=$KIT/etc/OpenCL/vendors; clinfo' 2>&1
echo "== vainfo"; LD_LIBRARY_PATH=$V/lib LIBVA_DRIVERS_PATH=$V/lib/va LIBVA_DRIVER_NAME=i965 $V/bin/vainfo --display drm --device /dev/dri/renderD128 -a 2>&1
} > $OUT
grep -c . $OUT

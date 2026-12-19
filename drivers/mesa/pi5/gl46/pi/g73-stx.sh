#!/bin/bash
# DEBUG 9006: TLB stencil write experiment (stencilx) on the g73 kit, several specifiers/orders.
cd ~/claude-gl46; kit=$(pwd)/g73/kit; o=$(pwd)/out-g73; mkdir -p $o/home
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > $o/egl.json
d0=$(dmesg | grep -c "Resetting GPU")
for v in "" "V3D_STENCIL_FIRST=1" "V3D_STENCIL_SPEC=0x90" "V3D_STENCIL_SPEC=0x98" "V3D_STENCIL_SPEC=0x9c"; do
  echo "[$v] $(env HOME=$o/home __EGL_VENDOR_LIBRARY_FILENAMES=$o/egl.json LD_LIBRARY_PATH=$kit MESA_SHADER_CACHE_DISABLE=true V3D_STENCIL_EXPORT=1 $v timeout 30 $kit/stencilx 2>&1 | tail -1)"
done
echo "new GPU resets: $(( $(dmesg | grep -c "Resetting GPU") - d0 ))"

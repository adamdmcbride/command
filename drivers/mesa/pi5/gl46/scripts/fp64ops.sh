# fp64ops.sh RUN: per-op soft-fp64 size and compile time under the no-device shim (guest).
set -u
W=/mnt/command-os/work; R=$W/claude-gl46; o=$R/$1; p=$W/gl27-1216.6Rx9HcBx/work; O=$W/gl27-1216.6Rx9HcBx
t=$(mktemp -d); trap 'rm -rf $t' EXIT
mkdir $t/l; cp $o/out/lib* $t/l/; (cd $t/l; ln -s libEGL_mesa.so.0.0.0 libEGL_mesa.so.0; ln -s libgbm.so.1.0.0 libgbm.so.1)
echo '{"file_format_version":"1.0.0","ICD":{"library_path":"libEGL_mesa.so.0"}}' > $t/vendor.json
dl=$O/deps/usr/lib/aarch64-linux-gnu
g++ -O1 -Wall -Werror -I$O/deps/usr/include $R/fp64ops.cpp -L$dl -Wl,-rpath-link,$dl -lEGL -lGL -o $t/fp64ops || exit 2
(cd $t; env HOME=$t MESA_SHADER_CACHE_DISABLE=true V3D_DEBUG=shaderdb __EGL_VENDOR_LIBRARY_FILENAMES=$t/vendor.json \
  timeout 300 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" LD_LIBRARY_PATH=$t/l:$dl:$O/sdk/usr/lib/aarch64-linux-gnu $t/fp64ops 2>&1) |
  awk '/^FP64OPS/{print} /SHADER-DB.*MESA_SHADER_FRAGMENT shader/{sub(/.*shader: /,""); print "   FS " $0}' | grep -v "ff-fs" | cut -c1-150

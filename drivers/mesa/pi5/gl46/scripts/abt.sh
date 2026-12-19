# Rerun the asserting probes of a build under a SIGABRT backtracer and resolve frames.  abt.sh RUN
set -u
W=/mnt/command-os/work; R=$W/claude-gl46; o=$R/$1; p=$W/gl27-1216.6Rx9HcBx/work
t=$(mktemp -d); trap 'rm -rf $t' EXIT
gcc -shared -fPIC -O1 -o $t/sigbt.so $R/sigbt.c -ldl
mkdir $t/l; cp $o/out/* $t/l/; (cd $t/l; ln -s libEGL_mesa.so.0.0.0 libEGL_mesa.so.0; ln -s libgbm.so.1.0.0 libgbm.so.1)
echo '{"file_format_version":"1.0.0","ICD":{"library_path":"libEGL_mesa.so.0"}}' > $t/vendor.json
dl=$W/gl27-1216.6Rx9HcBx/deps/usr/lib/aarch64-linux-gnu
for prog in probe shaderops; do
  echo "=== $prog"
  ov=; [ $prog = probe ] && ov="MESA_GL_VERSION_OVERRIDE=4.5 MESA_GLSL_VERSION_OVERRIDE=450"
  (cd $t; env $ov HOME=$t PROBE_NOGPU=1 MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$t/vendor.json \
    timeout 120 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so $t/sigbt.so" LD_LIBRARY_PATH=$t/l:$dl:$W/gl27-1216.6Rx9HcBx/sdk/usr/lib/aarch64-linux-gnu stdbuf -oL $t/l/$prog > $t/$prog.out 2> $t/$prog.err; echo "rc=$?"; head -3 $t/$prog.err)
  grep -v "Export failed" $t/$prog.out | grep -v "^ " | tail -8
  grep "Assertion" $t/$prog.err | head -2
  grep "^BT" $t/$prog.err | head -16 | while read -r _ lib off sym; do
    case $lib in *libgallium*) echo "  $(addr2line -f -C -e $lib $off | tr '\n' ' ' | sed "s|$W/||g")";; *) echo "  $lib $sym";; esac; done
done

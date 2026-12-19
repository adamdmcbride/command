set -u
W=/mnt/command-os/work; R=$W/claude-gl46; o=$R/$1; p=$W/gl27-1216.6Rx9HcBx/work
t=$(mktemp -d); trap 'rm -rf $t' EXIT
mkdir $t/l; cp $o/out/* $t/l/; (cd $t/l; ln -s libEGL_mesa.so.0.0.0 libEGL_mesa.so.0; ln -s libgbm.so.1.0.0 libgbm.so.1)
echo '{"file_format_version":"1.0.0","ICD":{"library_path":"libEGL_mesa.so.0"}}' > $t/vendor.json
dl=$W/gl27-1216.6Rx9HcBx/deps/usr/lib/aarch64-linux-gnu
for c in intfn2 fatomic mview ballot septf vpswz teslayer csderiv tesssbo half msrtt tbo cfmt wrapemu astcdm ffilter minmax snormrt ; do
  (cd $t; env HOME=$t PROBE_NOGPU=1 MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$t/vendor.json timeout 60 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" LD_LIBRARY_PATH=$t/l:$dl:$W/gl27-1216.6Rx9HcBx/sdk/usr/lib/aarch64-linux-gnu $t/l/shaderops $c > $t/o 2>$t/e; echo "$c rc=$? $(grep -h Assertion $t/e | cut -c1-120)") 2>/dev/null
done

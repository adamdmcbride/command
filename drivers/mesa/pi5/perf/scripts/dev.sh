# Incremental dev build for the perf lane (M5 Lima guest; run through dev-m5.sh). The parent build tree is
# extracted once into $R/dev (persistent, on the M5 disk) and bound at /home/adam.guest like build.sh's tmpfs,
# so the configured meson dir stays valid. Each run checks out REF from $R/src (git) in dev/mesa-main and lets
# ninja rebuild only what changed, then copies a kit to $R/$RUN/kit. Release builds still go through build.sh.
#   RUN=d1 REF=own bash dev.sh       (INIT=1 the first time)
set -euo pipefail
umask 077
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-perf run=${RUN:?} ref=${REF:?} bdir=${BDIR:-mc-build-pf} cflags=${CFLAGS_EXTRA:-}
export R run orig ref bdir cflags MESON_EXTRA
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail; umask 077
test ! -e /dev/dri; mkdir -p "$R/dev" "$R/shadow-dev"; test ! -e "$R/$run"; mkdir "$R/$run"; log=$R/$run
exec 3>&1; exec >> "$log/chain" 2>&1; trap 'rc=$?; echo "$rc" > "$log/rc"; tail -15 "$log/chain" >&3; exit "$rc"' EXIT
mount -t tmpfs -o size=128m,nodev,nosuid tmpfs "$R/shadow-dev"; mkdir "$R/shadow-dev"/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$orig/sdk/usr:/usr,upperdir=$R/shadow-dev/up,workdir=$R/shadow-dev/work" "$R/shadow-dev/usr"
mount --bind "$R/shadow-dev/usr" /usr
z=/home/adam.guest; mount --bind "$R/dev" "$z"; cd "$z"
mkdir -p home tmp cache; export HOME="$z/home" TMPDIR="$z/tmp" XDG_CACHE_HOME="$z/cache" CCACHE_DISABLE=1 PYTHONDONTWRITEBYTECODE=1
p=$orig/work
lib=$(readlink -f /usr/lib/aarch64-linux-gnu/libexpat.so.1); test "$lib" = /usr/lib/aarch64-linux-gnu/libexpat.so.1.13.0
for f in expat.h expat_external.h; do mount --bind "$p/$f" "/usr/include/$f"; done
mount --bind "$p/libexpat.so.1.11.2" "$lib"
if test "${INIT:-0}" = 1; then
 test ! -e mesa-main
 tar --no-same-owner --zstd -xf "$orig/build4/parent.tar.zst" 2> "$log/tar.err" || :
 # the M5 shared folder refuses some symlinks (.clang-format, docs); none is a build input
 git -C mesa-main config core.symlinks false
 { echo '/*'; grep -o 'mesa-main/[^:]*' "$log/tar.err" | sed 's#^mesa-main#!#'; } > "$z/sparse.txt"
 git -C mesa-main sparse-checkout set --no-cone --stdin < "$z/sparse.txt"
 echo "tar refused $(grep -c 'Cannot open' "$log/tar.err") files: $(grep -o 'mesa-main/[^:]*' "$log/tar.err" | grep -vc 'clang-format\|\.md$') of them not .clang-format/.md" >&3
 git -C mesa-main fetch -q "$R/src" "+refs/heads/perf:refs/remotes/perf/perf"
 git -C mesa-main checkout -q -f perf/perf; git -C mesa-main clean -fdq
 echo INIT_DONE
fi
# BDIR other than mc-build-pf: a second build dir configured like the parent (meson-private/cmd_line.txt) plus CFLAGS_EXTRA.
if test "$bdir" != mc-build-pf && test ! -e "$bdir/build.ninja"; then
 opts=$(sed -n '/^\[options\]/,/^\[/p' mc-build-pf/meson-private/cmd_line.txt | grep ' = ' | sed 's/ = /=/' | sed 's/^/-D/' | tr '\n' ' ')
 for x in ${MESON_EXTRA:-}; do k=${x%%=*}; opts=$(echo " $opts " | sed "s# $k=[^ ]*# #"); done
 eval meson setup "$bdir" mesa-main $opts ${MESON_EXTRA:-} -Dc_args="'$cflags'" -Dcpp_args="'$cflags'" > "$log/setup.log" 2>&1 || { tail -20 "$log/setup.log"; exit 1; }
 echo "SETUP $bdir c_args=$cflags"
fi
git -C mesa-main fetch -q "$R/src" "+refs/heads/$ref:refs/remotes/perf/$ref"
git -C mesa-main checkout -q -f "perf/$ref"; git -C mesa-main clean -fdq
git -C mesa-main log -1 --format="REF $ref %h %s"
libpath=$bdir/src/gallium/targets/dri/libgallium-27.0.0-devel.so
vkpath=$bdir/src/broadcom/vulkan/libvulkan_broadcom.so
nice -n15 ninja -C "$bdir" -j6 src/gallium/targets/dri/libgallium-27.0.0-devel.so src/broadcom/vulkan/libvulkan_broadcom.so src/egl/libEGL_mesa.so.0.0.0 src/gbm/libgbm.so.1.0.0 src/glx/libGLX_mesa.so.0.0.0 src/gallium/targets/dril/libdril_dri.so src/gbm/backends/dri/dri_gbm.so > "$log/build.log" 2>&1 || { grep -E 'FAILED|error:' "$log/build.log" | cut -c1-300 | head -20; exit 1; }
echo "steps $(grep -c '^\[' "$log/build.log") warnings $(grep -c 'warning:' "$log/build.log" || :)"
k=$log/kit; mkdir "$k"; cp "$libpath" "$vkpath" $bdir/src/egl/libEGL_mesa.so.0.0.0 $bdir/src/gbm/libgbm.so.1.0.0 $bdir/src/glx/libGLX_mesa.so.0.0.0 $bdir/src/gallium/targets/dril/libdril_dri.so "$k/"
find $bdir/src/gbm -name dri_gbm.so -exec cp {} "$k/" \;
(cd "$k"; ln -s libEGL_mesa.so.0.0.0 libEGL_mesa.so.0; ln -s libgbm.so.1.0.0 libgbm.so.1; ln -s libGLX_mesa.so.0.0.0 libGLX_mesa.so.0; sha256sum * > SHA256SUMS 2>/dev/null || :)
sha256sum "$libpath" "$vkpath"
echo DONE
IN

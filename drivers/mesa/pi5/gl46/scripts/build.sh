# GL 4.6 lane build. Runs inside the M5 Lima guest (see run-m5.sh). Private namespace, tmpfs,
# no GPU device. Same setup as combined/scripts/combine.sh: Codex's gl27-1216 parent build,
# reversed to clean Mesa 5040b58efe, then Pi5-next.patch and the gl46 series applied strictly.
# Then: build GL + Vulkan + EGL/GBM, record caps (glcaps + Codex's limits), run the version
# explainer (diagnostic rebuild of version.c only, after the kept libraries are copied out),
# run the offline checks T1-T5 (combined/scripts/tests.sh) and the gl46 checks (checks.sh).
# Results go to $R/$run.  Settings: RUN, KIT=1 (Pi kit), SERIES (file in $R/in, default series),
# NOTESTS=1, NOEXPLAIN=1, ASSERTS=1 (b_ndebug=false: asserts on, for latent-assert hunts).
set -euo pipefail
umask 077
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx
R=$PWD/claude-gl46; run=${RUN:-g1}
W=$PWD
export R run orig W
test ! -e "$R/$run"
trap 'rc=$?; if findmnt -rn -M "$R/shadow" || findmnt -rn -M "$R/$run/ram";then echo MOUNT_HOLD;exit 99;fi;echo CLEAN_NAMESPACE rc=$rc' EXIT
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail; umask 077
mkdir -p "$R/shadow";test ! -e /dev/dri;mkdir "$R/$run";log="$R/$run";exec 3>&1;exec >> "$log/chain" 2>&1;trap 'rc=$?;echo "$rc" > "$log/rc"; tail -40 "$log/chain" >&3;exit "$rc"' EXIT
mount -t tmpfs -o size=128m,nodev,nosuid tmpfs "$R/shadow"
mkdir "$R/shadow"/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$orig/sdk/usr:/usr,upperdir=$R/shadow/up,workdir=$R/shadow/work" "$R/shadow/usr"
mount --bind "$R/shadow/usr" /usr
z=/home/adam.guest
mkdir "$log/ram";mount -t tmpfs -o size=3400m,nodev,nosuid tmpfs "$log/ram"
mount --bind "$log/ram" "$z";test "$log/ram" -ef "$z"
cd "$z";export HOME="$z/home" TMPDIR="$z/tmp" XDG_CACHE_HOME="$z/cache" CCACHE_DISABLE=1 PYTHONDONTWRITEBYTECODE=1
mkdir home tmp cache;ulimit -c 0
echo "34115448547e09ca26c10467de1cc95e63535a1483de46c3f535d04444887222  $orig/work.sha" | sha256sum -c -
cp -a "$orig/work" "$z/input";p=$z/input
(cd input;sha256sum --quiet -c "$orig/work.sha" stage.sha series.sha add.sha)
lib=$(readlink -f /usr/lib/aarch64-linux-gnu/libexpat.so.1)
test "$lib" = /usr/lib/aarch64-linux-gnu/libexpat.so.1.13.0
for f in expat.h expat_external.h;do mount --bind "$p/$f" "/usr/include/$f";done
mount --bind "$p/libexpat.so.1.11.2" "$lib";sha256sum -c "$p/visible.sha"
echo "9ad7efb3d70109c798cceaf46e38f5653ccfe7838a4400d0c7aa96fe0c44003c  $orig/build4/parent.tar.zst"|sha256sum -c -
(cd "$orig/build4";sha256sum --quiet -c parent.sha256)
tar --no-same-owner --zstd -xf "$orig/build4/parent.tar.zst"
libpath=mc-build-pf/src/gallium/targets/dri/libgallium-27.0.0-devel.so
vkpath=mc-build-pf/src/broadcom/vulkan/libvulkan_broadcom.so
hdr=mesa-main/src/mesa/state_tracker/command_bc_shaders.h
test "$(git -C mesa-main rev-parse HEAD)" = 5040b58efe5f8b3894ef58aafa6b9ea67698f25f
cmp "$orig/build4/parent.so" "$libpath";cmp "$p/saved.h" "$hdr"
# --- back to clean 5040b58efe, as port17/deliver2.cmd does
rm "$hdr"
git -C mesa-main apply -R "$p/group.patch";git -C mesa-main apply -R "$p/uniform.patch"
tac "$p/series.sha"|while read -r hash f;do git -C mesa-main apply -R "$p/$f";done
git -C mesa-main diff --exit-code --stat HEAD; test -z "$(git -C mesa-main status --porcelain)"
echo CLEAN_BASE
# --- Pi5-next, then the gl46 series, every patch strictly
echo "d9fc6f7ad0c43cb73d40b1c1f02b77ec956f6275aae8eef49d86aafec4500cf0  $R/in/Pi5-next.patch" | sha256sum -c -
git -C mesa-main apply --whitespace=error-all "$R/in/Pi5-next.patch"; echo Pi5-next.patch >> "$log/applied"
series=$R/in/${SERIES:-series}
if test -e "$series"; then
 while read -r f; do case "$f" in ''|'#'*) continue;; esac
  git -C mesa-main apply --whitespace=error-all "$R/in/$f" || { echo "REFUSED $f" >&3; exit 5; }
  echo "$f" >> "$log/applied"; done < "$series"
 (cd "$R/in"; grep -v "^#" "$series" | xargs -r sha256sum || :) > "$log/series.sha"
fi
cat "$log/applied" >&3
(cd mesa-main; git add -N . >/dev/null 2>&1; git diff HEAD) > "$log/stack.patch"
if test "${ASSERTS:-0}" = 1; then
 meson configure mc-build-pf -Db_ndebug=false >"$log/asserts.log" 2>&1 || { tail -5 "$log/asserts.log" >&3; exit 7; }
 meson introspect --buildoptions mc-build-pf > "$log/buildoptions.json"; grep -o '"name": "b_ndebug"[^}]*' "$log/buildoptions.json" | sed 's/^/ASSERTS /' >&3
fi
rebuild(){
 nice -n15 ninja -C mc-build-pf -j6 src/compiler/glsl/glsl_compiler src/gallium/targets/dri/libgallium-27.0.0-devel.so src/broadcom/vulkan/libvulkan_broadcom.so src/egl/libEGL_mesa.so.0.0.0 src/gbm/libgbm.so.1.0.0 >"$log/$1.log" 2>&1||{ grep -E 'FAILED|error:|^ninja: error' "$log/$1.log"|cut -c1-300|head -20 >&3;exit 1; }
 sha256sum "$libpath" "$vkpath" |tee "$log/$1.sha" >&3
 echo "warnings $(grep -c 'warning:' "$log/$1.log")" >&3
}
rebuild build
mkdir "$log/out"; cp "$libpath" "$vkpath" mc-build-pf/src/egl/libEGL_mesa.so.0.0.0 mc-build-pf/src/gbm/libgbm.so.1.0.0 "$log/out/"
find mc-build-pf/src/gbm -name 'dri_gbm.so' -exec cp {} "$log/out/" \;
(cd "$log/out"; sha256sum * > SHA256SUMS)
# --- capability check under the no-device shim, as Codex does
inc="$orig/deps/usr/include"; dl="$orig/deps/usr/lib/aarch64-linux-gnu"
mkdir loader
ln -s "$p/libexpat.so.1.11.2" loader/libexpat.so.1
ln -s "$z/$libpath" "loader/${libpath##*/}"
path="$z/loader:$z/mc-build-pf/src/gbm:$z/mc-build-pf/src/egl"
echo '{"file_format_version":"1.0.0","ICD":{"library_path":"libEGL_mesa.so.0"}}' >"$z/vendor.json"
export __EGL_VENDOR_LIBRARY_FILENAMES="$z/vendor.json" MESA_SHADER_CACHE_DISABLE=true
gcc -O1 -Wall -Werror -I"$inc" "$R/glcaps.c" -L"$dl" -Wl,-rpath-link,"$dl" -lEGL -lGL -o "$z/glcaps"
cp "$z/glcaps" "$log/out/glcaps"
printf '#!/bin/sh\nexec env LD_PRELOAD="%s" LD_LIBRARY_PATH="%s" "$@"\n' "$p/libv3d_noop_drm_shim.so" "$path:$dl" > "$z/shim"; chmod +x "$z/shim"; shim=$z/shim
timeout 60 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" LD_LIBRARY_PATH="$path" "$orig/loader1/limits" >"$log/limits.caps" 2>"$log/limits.err" || echo LIMITS_FAILED >&3
timeout 60 "$shim" "$z/glcaps" >"$log/glcaps.txt" 2>"$log/glcaps.err" || echo GLCAPS_FAILED >&3
grep -E '^(VERSION|GLSL|REQUEST)' "$log/glcaps.txt" >&3 || :
# Extension gaps against Mesa's own extension table (scripts/ext-gap.py, reasons in ext-reasons.tsv)
python3 "$R/ext-gap.py" mesa-main/src/mesa/main/extensions_table.h "$log/glcaps.txt" "$R/ext-reasons.tsv" >"$log/extgap.txt" 2>&1 || echo EXTGAP_FAILED >&3
grep '^GAPCOUNT' "$log/extgap.txt" >&3 || :
# --- gl46 checks that need the kept libraries (before the diagnostic rebuild)
if test -z "${NOTESTS:-}"; then
 if test -e "$R/tests.sh"; then source "$R/tests.sh"; fi
 if test -e "$R/checks.sh"; then source "$R/checks.sh"; fi
fi
# --- the version explainer: diagnostic rebuild of version.c only; kept libraries are already in out/
if test -z "${NOEXPLAIN:-}"; then
 python3 "$R/explain-gen.py" mesa-main > "$log/explain.patch"
 git -C mesa-main apply "$log/explain.patch"
 nice -n15 ninja -C mc-build-pf -j6 src/gallium/targets/dri/libgallium-27.0.0-devel.so >"$log/explain.log" 2>&1 || { tail -5 "$log/explain.log" >&3; exit 6; }
 MESA_GL46_EXPLAIN=1 timeout 60 "$shim" "$z/glcaps" 46 >/dev/null 2>"$log/explain.err" || :
 grep '^GL46 ' "$log/explain.err" | sort -u -k2,2 -k4 > "$log/explain.txt" || :
 echo "=== MISSING for GL 4.6 core ($(grep -c MISSING "$log/explain.txt") items)" >&3
 grep MISSING "$log/explain.txt" >&3 || echo "none: GL 4.6 core reached" >&3
 git -C mesa-main apply -R "$log/explain.patch"
fi
# --- private Pi kit
if test "${KIT:-0}" = 1; then
 k="$log/kit"; mkdir "$k"; cp "$log/out"/* "$k"/
 (cd "$k"; ln -s libEGL_mesa.so.0.0.0 libEGL_mesa.so.0; ln -s libgbm.so.1.0.0 libgbm.so.1; sha256sum * > SHA256SUMS 2>/dev/null || :)
fi
echo DONE
IN

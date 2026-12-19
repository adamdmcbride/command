# R-0687 bundle copy of combined/scripts/combine.sh (perf lane, R=claude-perf/bundle). Runs inside the M5 Lima guest.
# FROMPATCH=1 PATCHFILE=Pi5-next.patch, then ORDER=1 stacks $R/$run.in/order.tsv one patch at a time: a patch already
# in the tree (reverse-applies) is recorded ALREADY_IN, one that does not apply is recorded REFUSED with its error; nothing
# is hand-fixed. SRCOUT=1 copies (tar -P on extract: GNU tar's delayed-symlink placeholders for "../" links fail
# on the virtiofs mount inside the user namespace, "Cannot open: Permission denied", rc=2; b1220) SRCOUT=1 copies the patched tree (no .git) to $R/$run/src for the rusticl build.
# Original header: Private namespace, tmpfs, no GPU device.
# Reproduces Codex's port17 driver from Pi5.patch, then stacks the newer lane fixes one at a time,
# builds GL + Vulkan and records which fixes applied. Outputs to $R/$run.
set -euo pipefail
umask 077
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx
R=$PWD/claude-perf/bundle; run=${RUN:-c1}
W=$PWD
export R run orig W
test ! -e "$R/$run"
trap 'rc=$?; if findmnt -rn -M "$R/shadow" || findmnt -rn -M "$R/$run/ram";then echo MOUNT_HOLD;exit 99;fi;echo CLEAN_NAMESPACE rc=$rc' EXIT
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail; umask 077
mkdir -p "$R/shadow";test ! -e /dev/dri;mkdir "$R/$run";log="$R/$run";exec 3>&1;exec >> "$log/chain" 2>&1;trap 'rc=$?;echo "$rc" > "$log/rc"; tail -25 "$log/chain" >&3;exit "$rc"' EXIT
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
echo "006215b54d9373cd893b8043c6e4e88a0bc7ffd93d16704bd7514b6848c703f7  $libpath" |sha256sum -c -
# --- back to clean 5040b58efe, as port17/deliver2.cmd does
rm "$hdr"
git -C mesa-main apply -R "$p/group.patch";git -C mesa-main apply -R "$p/uniform.patch"
tac "$p/series.sha"|while read -r hash f;do git -C mesa-main apply -R "$p/$f";done
git -C mesa-main diff --exit-code --stat HEAD; test -z "$(git -C mesa-main status --porcelain)"
echo CLEAN_BASE
# --- collect the lane inputs
f=$z/fwd; mkdir "$f"
cp "$p"/*.patch "$f"/
cp "$W"/indirect46.CtWDola6/tess2.in/*.patch "$f"/ 2>/dev/null || :
cp "$W"/spanmore46.w3GGnQpq/loop18.in/*.patch "$f"/
cp "$W"/patchio46.BUtsCHSY/ss1.in/*.patch "$f"/
x=$z/extra; mkdir "$x"
cp "$W"/port17.1vfCaNKG/deliver2/Pi5.patch "$x"/
echo "232302e68350f69d6b15e75591d3be5a32521f704d953630010406d8805955e9  $x/Pi5.patch"|sha256sum -c -
cp "$W"/claude-combine18/rsqrt.patch "$x"/rsqrt.patch
cp "$W"/narrow46.5N30yRRY/fp2.in/narrow.patch "$x"/narrow.patch
cp "$W"/native18.zLbL3HEr/carry/in/combined.patch "$x"/carry.patch
echo "1b495ca2286dda7c7593f9e85eadb6b338e975cd955fd56f9f4b78e4862254d1  $x/carry.patch"|sha256sum -c -
(cd "$f"; sha256sum *.patch) > "$log/fwd.sha"; (cd "$x"; sha256sum *.patch) > "$log/extra.sha"
ls "$x" >&3
rebuild(){
 nice -n15 ninja -C mc-build-pf -j6 src/compiler/glsl/glsl_compiler src/gallium/targets/dri/libgallium-27.0.0-devel.so src/broadcom/vulkan/libvulkan_broadcom.so >"$log/$1.log" 2>&1||{ grep -E 'FAILED|error:|^ninja: error' "$log/$1.log"|cut -c1-220|head -12;exit 1; }
 sha256sum "$libpath" "$vkpath" |tee "$log/$1.sha"
}
kit(){ # dest: GL/EGL/GBM/Vulkan libraries of the current tree, for private use on the Pi
 nice -n15 ninja -j6 -C mc-build-pf src/egl/libEGL_mesa.so.0.0.0 src/gbm/libgbm.so.1.0.0 > "$log/kit-$(basename "$1").log" 2>&1 || { tail -5 "$log/kit-$(basename "$1").log";exit 2; }
 mkdir -p "$1"; cp "$libpath" "$vkpath" mc-build-pf/src/egl/libEGL_mesa.so.0.0.0 mc-build-pf/src/gbm/libgbm.so.1.0.0 "$1"/
 find mc-build-pf/src/gbm -name 'dri_gbm.so' -exec cp {} "$1"/ \;
 (cd "$1"; sha256sum * > SHA256SUMS)
}
try(){ # name file
 if git -C mesa-main apply --check "$2" 2>"$log/check.$1.err"; then git -C mesa-main apply "$2"; echo "$1" >> "$log/applied"; echo "APPLIED $1"
 else echo "$1" >> "$log/refused"; echo "REFUSED $1: $(head -2 "$log/check.$1.err"|tr '\n' ' ')"; fi; }
if test "${FROMPATCH:-0}" = 1; then
 cp "$R/${PATCHFILE:-Combined.patch}" "$x/Combined.patch"; (cd "$x"; sha256sum Combined.patch) >&3
 git -C mesa-main apply --check --whitespace=error-all "$x/Combined.patch"
 git -C mesa-main apply --whitespace=error-all "$x/Combined.patch"; echo Combined.patch >> "$log/applied"
 if test -n "${EXTRAPATCH:-}"; then
  git -C mesa-main apply --whitespace=error-all "$R/$EXTRAPATCH"; echo "$EXTRAPATCH" >> "$log/applied"
  (cd "$R"; sha256sum "$EXTRAPATCH") >&3
 fi
 if test "${ORDER:-0}" = 1; then
  : > "$log/bundle.tsv"
  while IFS=$'\t' read -r n lane name f; do
   case $n in ''|\#*) continue;; esac
   pf="$R/$run.in/patches/$f"
   if git -C mesa-main apply --check -R "$pf" 2>/dev/null; then st=ALREADY_IN
   elif git -C mesa-main apply --check "$pf" 2>"$log/check.$n.err"; then git -C mesa-main apply "$pf"; st=APPLIED
   else st="REFUSED $(head -2 "$log/check.$n.err" | tr '\n\t' '  ' | cut -c1-200)"; fi
   printf '%s\t%s\t%s\t%s\n' "$n" "$lane" "$name" "$st" | tee -a "$log/bundle.tsv" >&3
  done < "$R/$run.in/order.tsv"
  echo "BUNDLE applied=$(grep -c $'\tAPPLIED' "$log/bundle.tsv") already_in=$(grep -c $'\tALREADY_IN' "$log/bundle.tsv") refused=$(grep -c $'\tREFUSED' "$log/bundle.tsv")" | tee -a "$log/bundle.tsv" >&3
 fi
 if test "${MERGE:-0}" = 1; then
  (cd "$R/mergefix" && find . -type f | sed 's#^\./##') | while read -r f; do cp "$R/mergefix/$f" "mesa-main/$f"; echo "merged $f" >> "$log/applied"; done
  (cd "$R/mergefix" && find . -type f -exec sha256sum {} +) > "$log/mergefix.sha"
 fi
else
# --- step 1: Codex's tested driver
git -C mesa-main apply --whitespace=error-all "$x/Pi5.patch"; echo Pi5.patch >> "$log/applied"
rebuild pi5
test "${KIT:-0}" = 1 && kit "$log/kit-pi5"
grep -q '^d1e0c0b18b18806c688c3427afffa92014b9aab9e871244c522c3890b126fe3f ' "$log/pi5.sha" && echo PI5_GL_REPRODUCED || echo PI5_GL_DIFFERS
grep -q '^5f3ef4e12b2222fb3093d8e5d6bb1e0f4b4d920a4031f8e0ae7d5206200b664f ' "$log/pi5.sha" && echo PI5_VK_REPRODUCED || echo PI5_VK_DIFFERS
# --- step 2: the forward GL chain after gsvertex (join46 order), then the extra fixes
for n in vs-8e12d979 bounds close report tes count-replay unused saved first second holes span selector vertexloop controlpoint slice gl-short components array element fixed match weight linear origin diagonal guard member width end;do
 try "$n" "$f/$n.patch"; done
for n in rsqrt narrow carry;do test -e "$x/$n.patch" && try "$n" "$x/$n.patch" || echo "MISSING $n"; done
if test "${SPEED:-0}" = 1; then source "$R/speed.sh"; fi
fi
git -C mesa-main diff HEAD > "$log/combined.patch"
git -C mesa-main status --porcelain | grep '^??' | cut -c4- > "$log/untracked" || :
(cd mesa-main; git add -N . >/dev/null 2>&1; git diff HEAD) > "$log/combined-full.patch"
rebuild combined
test "${KIT:-0}" = 1 && kit "$log/kit-combined"
if test -n "${GPUTEST:-}"; then
 inc="$orig/deps/usr/include"; dl="$orig/deps/usr/lib/aarch64-linux-gnu"
 for t in ${GPUTEST//,/ }; do
  g++ -std=c++17 -O2 -Wall -Wextra -Werror -fno-fast-math -ffp-contract=off -I"$inc" -I"$inc/libdrm" -I"$p/stable" -I"$W/patchio46.BUtsCHSY/ss1.in" "$R/$t" -L"$dl" -Wl,-rpath-link,"$dl" -lGL -lEGL -pthread -o "$log/kit-combined/${t%.cpp}"
  (cd "$log/kit-combined"; sha256sum "${t%.cpp}") >&3
 done
fi
# --- capability check under the no-device shim, as Codex does
nice -n15 ninja -j6 -C mc-build-pf src/egl/libEGL_mesa.so.0.0.0 src/gbm/libgbm.so.1.0.0 > "$log/egl.log" 2>&1 || { tail -5 "$log/egl.log";exit 2; }
mkdir loader
ln -s "$p/libexpat.so.1.11.2" loader/libexpat.so.1
ln -s "$z/$libpath" "loader/${libpath##*/}"
path="$z/loader:$z/mc-build-pf/src/gbm:$z/mc-build-pf/src/egl"
echo '{"file_format_version":"1.0.0","ICD":{"library_path":"libEGL_mesa.so.0"}}' >"$z/vendor.json"
export __EGL_VENDOR_LIBRARY_FILENAMES="$z/vendor.json" MESA_SHADER_CACHE_DISABLE=true
timeout 60 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" LD_LIBRARY_PATH="$path" "$orig/loader1/limits" >"$log/combined.caps" 2>"$log/combined.capserr" || { tail -6 "$log/combined.capserr"; echo CAPS_FAILED; }
grep -E 'RENDERER|VERSION' "$log/combined.caps" | head -6 || :
# keep the built libraries
mkdir "$log/out"; cp "$libpath" "$vkpath" "$log/out/"
cp mc-build-pf/src/egl/libEGL_mesa.so.0.0.0 mc-build-pf/src/gbm/libgbm.so.1.0.0 "$log/out/" 2>/dev/null || :
# --- PREFIX=1: a full install prefix, same layout as /opt/command-os/mesa-command
if test "${PREFIX:-0}" = 1; then
 nice -n15 ninja -C mc-build-pf -j6 > "$log/prefix-build.log" 2>&1 || { grep -E 'FAILED|error:' "$log/prefix-build.log"|head -8; exit 3; }
 DESTDIR="$log/prefix" nice -n15 meson install -C mc-build-pf --no-rebuild > "$log/prefix-install.log" 2>&1 || { tail -8 "$log/prefix-install.log"; exit 3; }
 # V3DV needs libdisplay-info.so.2; Command OS has only .so.3, so bundle 0.2.0 as mesa-command does
 pl=$(dirname "$(find "$log/prefix" -name libvulkan_broadcom.so | head -1)")
 cp -a "$orig/sdk/usr/lib/aarch64-linux-gnu/libdisplay-info.so.0.2.0" "$pl/"; ln -sf libdisplay-info.so.0.2.0 "$pl/libdisplay-info.so.2"
 echo "f0eb42a867019d823099d5f50b943c54e47a06dfe0729ebc83ead2271ffbc49d  $pl/libdisplay-info.so.0.2.0" | sha256sum -c -
 (cd "$log/prefix" && find . \( -type f -o -type l \) | sort > "$log/prefix.files")
 bad=0; for f in $(find "$log/prefix" -name '*.so*' -type f); do nm -D --undefined-only "$f" 2>/dev/null | grep -q 'XML_.*64$' && { echo "PREFIX_NEEDS_EXPAT29 $f"; bad=1; }; done
 test $bad = 0 && echo PREFIX_EXPAT_OK
 (cd "$log/prefix" && tar --zstd -cf "$log/prefix.tar.zst" . && sha256sum "$log/prefix.tar.zst") >&3
fi
if test "${SRCOUT:-0}" = 1; then tar -C mesa-main --exclude=.git -cf - . | (mkdir -p "$log/src" && tar -C "$log/src" -P -xf -); echo SRCOUT_DONE; fi
if test -e "$R/tests.sh"; then source "$R/tests.sh"; fi
echo DONE
IN

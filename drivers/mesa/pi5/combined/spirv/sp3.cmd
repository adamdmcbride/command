set -euo pipefail
umask 077
cd -P "$HOME/Developer/command-build"
test "$PWD" = ~/Developer/command-build.noindex
test "$(id -u)" = 501
base=$PWD
test "$(sysctl -n kern.memorystatus_vm_pressure_level)" = 1
df -Pk .|awk 'NR==2{exit !($4>15728640)}'
export GPU_TURN_DIR=$base
lane=gl27-claude
printf '%s\n' "e34b7b2fc5308957673b72b19ed7de62a721c03a52728962cd36f20b4ef52b86  $base/gpu-turn.sh" "39ccd5d02d7cfde31f50fcf7ab4afecb3d6c76672723b0f2a7f48f65509487a5  $base/build-lock.sh"|shasum -a256 -c - >/dev/null
"$base/gpu-turn.sh" quiet "$lane"
"$base/build-lock.sh" take "$lane"
trap '"$base/build-lock.sh" release "$lane" && echo LOCK_RELEASED >&2' EXIT
"$base/gpu-turn.sh" quiet "$lane"
test ! -d "$base/.gpu-timing.lock"
test "$(sysctl -n kern.memorystatus_vm_pressure_level)" = 1
df -Pk .|awk 'NR==2{exit !($4>15728640)}'
export LC_ALL=C
export PATH="$base/venv/bin:$PATH"
cd command-os
LIMA_HOME="$HOME/.command-vm" builder/tools/bin/limactl list command --format '{{.Status}}'|grep -Fx Running
builder/guest timeout 2600 bash -se <<'VM'
set -euo pipefail
umask 077
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx
prev=$PWD/port17.1vfCaNKG;export prev;R=$PWD/claude-combine18/spirv;run=sp3
cd "$R";export R run orig
trap 'rc=$?; if findmnt -rn -M "$R/shadow" || findmnt -rn -M "$R/$run/ram";then echo MOUNT_HOLD;exit 99;fi;echo CLEAN_NAMESPACE rc=$rc' EXIT
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail; umask 077
mkdir -p "$R/shadow";test ! -e /dev/dri;test ! -e "$R/$run";mkdir "$R/$run";log="$R/$run";exec 3>&1;exec >> "$log/chain" 2>&1;trap 'rc=$?;echo "$rc" > "$log/rc"; tail -10 "$log/chain" >&3;exit "$rc"' EXIT
mount -t tmpfs -o size=128m,nodev,nosuid tmpfs "$R/shadow"
mkdir "$R/shadow"/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$orig/sdk/usr:/usr,upperdir=$R/shadow/up,workdir=$R/shadow/work" "$R/shadow/usr"
mount --bind "$R/shadow/usr" /usr
z=/home/adam.guest
mkdir "$log/ram";mount -t tmpfs -o size=3100m,nodev,nosuid tmpfs "$log/ram"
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
from=build4
(cd "$orig/$from";sha256sum --quiet -c parent.sha256)
tar --no-same-owner --zstd -xf "$orig/$from/parent.tar.zst"
libpath=mc-build-pf/src/gallium/targets/dri/libgallium-27.0.0-devel.so
hdr=mesa-main/src/mesa/state_tracker/command_bc_shaders.h
test "$(git -C mesa-main rev-parse HEAD)" = 5040b58efe5f8b3894ef58aafa6b9ea67698f25f
cmp "$orig/$from/parent.so" "$libpath";cmp "$p/saved.h" "$hdr"
cp "$orig/$from/parent.sha" "$orig/$from/parent.so" "$log"
apply_one(){ git -C mesa-main apply --check "$p/$1";git -C mesa-main apply "$p/$1";echo "$1" >> "$log/applied"; }
rebuild(){
 nice -n15 ninja -C mc-build-pf -j5 src/compiler/glsl/glsl_compiler src/gallium/targets/dri/libgallium-27.0.0-devel.so >"$log/$1.log" 2>&1||{ grep -E 'FAILED|error:|unknown target|^ninja: error' "$log/$1.log"|cut -c1-200|head -10;exit 1; }
 sha256sum "$libpath" |tee "$log/$1.sha"
}

echo "006215b54d9373cd893b8043c6e4e88a0bc7ffd93d16704bd7514b6848c703f7  $libpath" |sha256sum -c -
cmp "$p/saved.h" "$hdr"; rm "$hdr"
git -C mesa-main apply -R "$p/group.patch";git -C mesa-main apply -R "$p/uniform.patch"
tac "$p/series.sha"|while read -r hash f;do git -C mesa-main apply -R "$p/$f";echo "$f" >> "$log/reversed";done
test "$(wc -l < "$log/reversed")" = 78;git -C mesa-main diff --exit-code --stat
echo "08935f8c6002048f4ffec7b24341a73e58fabab9877ab6a58310a7f2e8d1a1c7  $R/../Speed.patch"|sha256sum -c -
git -C mesa-main apply --whitespace=error-all "$R/../Speed.patch"
cp -R "$R/binary1" new; cp "$R/ingest2.patch" new/
(cd new;sha256sum --quiet -c inputs.sha)
inc="$orig/deps/usr/include";lib="$orig/deps/usr/lib/aarch64-linux-gnu"
nice -n15 g++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$inc" new/import.cpp -L"$lib" -Wl,-rpath-link,"$lib" -lGL -lEGL -o import >"$log/link" 2>&1 || { head -12 "$log/link";exit 1; }
cp import "$log/"
for f in tri.vert tag.frag spec.comp;do
 for rep in 1 2;do glslangValidator -G -o "$f.$rep.spv" "new/$f";done
 cmp "$f.1.spv" "$f.2.spv"
 spirv-opt --strip-debug "$f.1.spv" -o "$f.strip.spv"
 for rep in 1 strip;do spirv-val --target-env opengl4.0 "$f.$rep.spv";done
done
sha256sum -c new/modules.sha;cp *.spv "$log/"
export MESA_SHADER_CACHE_DISABLE=true
nice -n15 ninja -C mc-build-pf -j5 src/broadcom/qpu/libbroadcom_qpu.a src/egl/libEGL_mesa.so.0.0.0 src/gbm/libgbm.so.1.0.0 > "$log/egl.log" 2>&1||{ tail -8 "$log/egl.log";exit 2; }
(cd mc-build-pf
nice -n15 g++ @"$p/clear.flags" -std=c++17 -O2 -fPIC -shared -Wno-unused-parameter -Wno-unused-function -Wno-missing-field-initializers "$z/new/words.cpp" src/broadcom/qpu/libbroadcom_qpu.a -ldl -o "$log/words.so" >"$log/words.link" 2>&1||{ head -8 "$log/words.link";exit 2; }
)
mkdir loader
ln -s "$p/libexpat.so.1.11.2" loader/libexpat.so.1
ln -s "$z/$libpath" "loader/${libpath##*/}"
path="$z/loader:$z/mc-build-pf/src/gbm:$z/mc-build-pf/src/egl"
echo '{"file_format_version":"1.0.0","ICD":{"library_path":"libEGL_mesa.so.0"}}' >"$z/vendor.json"
export __EGL_VENDOR_LIBRARY_FILENAMES="$z/vendor.json"
for arm in base fixed undo again;do
 case "$arm" in
   fixed|again) git -C mesa-main apply --whitespace=error-all "$z/new/ingest2.patch";mode=on;;
   undo) git -C mesa-main apply -R "$z/new/ingest2.patch";mode=off;;
   base) mode=off;;
 esac
 rebuild "$arm"
 case "$arm" in
 base|undo) echo "d993ae70da9d30ecda2a264e38d7d7b34d905fb2ece0812c3bcca671310a493f  $libpath"|sha256sum -c -;;
 fixed) cp "$libpath" "$log/fixed.so";;
 again) cmp "$libpath" "$log/fixed.so";;
 esac
 timeout 35 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" LD_LIBRARY_PATH="$path" "$orig/loader1/limits" >"$log/$arm.caps"
 for rep in 1 2;do
  o="$log/$arm.$rep"
  timeout 45 env LD_DEBUG=libs LD_PRELOAD="$log/words.so:$p/libv3d_noop_drm_shim.so" LD_LIBRARY_PATH="$path" ./import "$mode" >"$o.out" 2>"$o.err"||{ tail -4 "$o.out";grep -E 'error|CHECK|unexpected|REFUSED|line=|gl=' "$o.err"|tail -8;exit 2; }
  grep -q 'calling init: .*loader/libgallium-27.0.0-devel.so' "$o.err"
  grep -qx "PASS mode=$mode hardware=0" "$o.out"
  if test "$mode" = on;then
    test "$(grep -c '^COMPUTE_DISPATCH' "$o.out")" = 6
    test "$(grep -c '^QPU stage=' "$o.out")" = 18
  fi
 done
 cmp "$log/$arm.1.out" "$log/$arm.2.out";tail -2 "$o.out"
done
cmp "$log/base.1.out" "$log/undo.1.out";cmp "$log/fixed.1.out" "$log/again.1.out"
git -C mesa-main apply -R "$z/new/ingest2.patch"
git -C mesa-main apply -R "$R/../Speed.patch";git -C mesa-main diff --exit-code --stat HEAD;test ! -e "$hdr";echo RESTORED_ALL
IN
VM

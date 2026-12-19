set -euo pipefail
umask 077
cd -P "$HOME/Developer/command-build"
test "$PWD" = ~/Developer/command-build.noindex
test "$(id -u)" = 501
base=$PWD
test "$(sysctl -n kern.memorystatus_vm_pressure_level)" = 1
df -Pk .|awk 'NR==2{exit !($4>15728640)}'
export GPU_TURN_DIR=$base
lane=gl27-joined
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
R=$PWD/port17.1vfCaNKG;Q=$PWD/indirect46.CtWDola6;run=deliver2; export Q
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
echo 'e76ba7b3866ea4e7a8f87460d7add1278c408122e63d70e99c261ec451b9eb40  /mnt/command-os/work/port17.1vfCaNKG/bundle/bundle.sha'|sha256sum -c -
b="$R/bundle"
(cd "$b";sha256sum --quiet -c bundle.sha; test "$(wc -l <order.txt)" = 134)
test ! -e "$hdr";cp "$b/saved.h" "$hdr"
while read -r name;do git -C mesa-main apply "$b/$name";done <"$b/order.txt"
(
cd mesa-main
file=src/mesa/state_tracker/quotient_nir.hpp
echo "764d60ce12629531c2482aec7ae75cc218ba43056745a51a6b211e2a13ac1de6  $file"|sha256sum -c -
cp "$file" "$z/quotient.orig"
sed -i '$ { /^$/d; }' "$file"
{ awk '/^\+\+\+ /{print $2}' "$b"/*.patch |cut -d/ -f2-; echo src/mesa/state_tracker/command_bc_shaders.h; } |LC_ALL=C sort -u >"$log/paths"
if grep -v '^src/' "$log/paths";then exit 2;fi
xargs -d '\n' sha256sum < "$log/paths" > "$log/content.sha"
git diff --binary --no-ext-diff HEAD >"$log/Pi5.patch"
while read -r f;do
 if ! git ls-files --error-unmatch -- "$f" >/dev/null 2>&1;then
   git diff --no-index --binary /dev/null "$f" >> "$log/Pi5.patch" || test "$?" = 1
 fi
done < "$log/paths"
git apply -R --check "$log/Pi5.patch"
cp "$z/quotient.orig" "$file"
tac "$b/order.txt"|while read -r f;do git apply -R "$b/$f";done
rm src/mesa/state_tracker/command_bc_shaders.h
git diff --exit-code --stat HEAD
git apply --whitespace=error-all --check "$log/Pi5.patch";git apply --whitespace=error-all "$log/Pi5.patch"
sha256sum --quiet -c "$log/content.sha"
)
target=src/broadcom/vulkan/libvulkan_broadcom.so
nice -n15 ninja -C mc-build-pf -j5 "$target" src/gallium/targets/dri/libgallium-27.0.0-devel.so >"$log/build" 2>&1||{ tail -8 "$log/build";exit 5; }
cmp "$R/joint2/pairvk.so" "mc-build-pf/$target"
cmp "$R/joint2/pairgl.so" "$libpath"
sha256sum "mc-build-pf/$target" "$libpath" "$log/Pi5.patch"
git -C mesa-main apply -R "$log/Pi5.patch"
git -C mesa-main diff --exit-code --stat HEAD
test ! -e "$hdr"
echo BOTH_MATCHED_AND_REVERSED
IN
VM

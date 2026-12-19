# Runs inside the M5 Lima guest (builder/guest). Private namespace, tmpfs, no GPU device.
# Reproduces Codex's port17 driver from Pi5.patch, then stacks the newer lane fixes one at a time,
# builds GL + Vulkan and records which fixes applied. Outputs to $R/$run.
set -euo pipefail
umask 077
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx
R=$PWD/claude-combine18; run=${RUN:-c1}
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
# --- three-way merge of the speed branch (soc40 lead c4b9cf15) into the combined driver
mkdir -p "$log"/{base,theirs,ours,merged}
w=/mnt/command-os/work
fin=$w/finite40.wJ79kGVz; sgs=$w/stablegs40.0YUpyaSw; co=$w/coord40.8Gqen5xj; ra=$w/ratio40.FuVHBuDO
speed=("$fin"/{quotient,signed,packed,floor,dynamic,cap,both,combo,signedroot,inverse,reuse,pair,curve,step,unit,finite}.patch "$sgs"/{vertex,factor,gsvertex}.patch "$co"/{compact,array,local,lazy,domain,refine,wide,square,estimate,quant}.patch "$co/input/relink.patch" "$co"/{fast,narrow,fold,packed,shared,select,shortids,cachekey}.patch "$ra/lit.patch")
cd mesa-main
git stash list >/dev/null
# BASE = build4 parent as extracted (006215b5 tree). Snapshot every path the speed series touches.
for s in "${speed[@]}"; do git apply --numstat "$s" | cut -f3; done | sort -u > "$log/paths"
while read -r f; do mkdir -p "$log/base/$(dirname "$f")"; [ -e "$f" ] && cp "$f" "$log/base/$f" || : ; done < "$log/paths"
for s in "${speed[@]}"; do git apply "$s"; done
while read -r f; do mkdir -p "$log/theirs/$(dirname "$f")"; [ -e "$f" ] && cp "$f" "$log/theirs/$f" || : ; done < "$log/paths"
for ((i=${#speed[@]}-1;i>=0;i--)); do git apply -R "${speed[i]}"; done
cd ..
cmp "$orig/build4/parent.so" "$libpath"
# back to clean, then OURS = clean + Pi5-combined
rm "$hdr"
git -C mesa-main apply -R "$p/group.patch";git -C mesa-main apply -R "$p/uniform.patch"
tac "$p/series.sha"|while read -r hash f;do git -C mesa-main apply -R "$p/$f";done
test -z "$(git -C mesa-main status --porcelain)"
git -C mesa-main apply --whitespace=error-all "$R/Combined.patch"
cd mesa-main
: > "$log/report"
while read -r f; do
  mkdir -p "$log/ours/$(dirname "$f")" "$log/merged/$(dirname "$f")"
  [ -e "$f" ] && cp "$f" "$log/ours/$f"
  b="$log/base/$f"; t="$log/theirs/$f"; o="$log/ours/$f"
  [ -e "$b" ] || : > "$b"; [ -e "$t" ] || : > "$t"; [ -e "$o" ] || : > "$o"
  if cmp -s "$b" "$t"; then echo "same-theirs $f" >> "$log/report"; continue; fi
  if cmp -s "$o" "$t"; then echo "already $f" >> "$log/report"; continue; fi
  cp "$o" "$log/merged/$f"
  if git merge-file -L ours -L base -L speed "$log/merged/$f" "$b" "$t"; then echo "clean $f" >> "$log/report"
  else echo "CONFLICT $f $(grep -c '^<<<<<<<' "$log/merged/$f")" >> "$log/report"; fi
done < "$log/paths"
cd ..
cat "$log/report" >&3
echo DONE
IN

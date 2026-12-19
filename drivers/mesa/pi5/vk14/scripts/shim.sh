# Runs inside the M5 guest: recompile tools/shaders into an existing build's kit
# and rerun shim tests on it (no rebuild), in the same private namespace with the
# SDK /usr overlay that vk14.sh uses.  bash shim.sh RUN test...
set -eu
cd /mnt/command-os/work
export orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-vk14 RUNDIR=$1; shift
export TESTS_TO_RUN="$*" SHOWERR=${SHOWERR:-0} DBG="${DBG:-}" ERRMAX=${ERRMAX:-20000}
unshare -Urm --propagation private bash -se <<'IN'
set -eu
s=$(mktemp -d); mkdir "$s"/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$orig/sdk/usr:/usr,upperdir=$s/up,workdir=$s/work" "$s/usr"
mount --bind "$s/usr" /usr
k=$R/$RUNDIR/kit
shim=$orig/work/libv3d_noop_drm_shim.so; [ -f "$k/libv3d_noop_drm_shim.so" ] && shim=$k/libv3d_noop_drm_shim.so
export HOME=$(mktemp -d) MESA_SHADER_CACHE_DISABLE=true
for f in "$R"/tools/shaders/*; do
 n=$(basename "$f")
 case "$n" in
  *.spvasm) spirv-as --target-env vulkan1.3 -o "$k/spv/${n%.spvasm}.comp.spv" "$f" > "$HOME/glslang.$n" 2>&1 || echo "SHADER_FAILED $n: $(head -2 "$HOME/glslang.$n" | tr '\n' ' ')" ;;
  *) glslangValidator -V --target-env vulkan1.3 -o "$k/spv/$n.spv" "$f" > "$HOME/glslang.$n" 2>&1 || echo "SHADER_FAILED $n: $(grep ERROR "$HOME/glslang.$n" | head -2 | tr '\n' ' ')" ;;
 esac
done
# rebuild the test programs against the Vulkan headers of the tree (copied to $R/include)
for tt in $TESTS_TO_RUN; do t=${tt%%:*}
 [ -f "$R/tools/$t.c" ] && gcc -std=gnu11 -O1 -g -Wall -Wno-unused-function -I"$R/include" "$R/tools/$t.c" -ldl -lm -o "$k/$t"
 # keep the kit sealed for pi.sh: the rebuilt tool's checksum
 if [ -f "$k/SHA256SUMS" ] && [ -f "$k/$t" ]; then
  n=$(sha256sum "$k/$t" | cut -d' ' -f1)
  sed -i -E "s|^[0-9a-f]{64}(  (\./)?$t)\$|$n\1|" "$k/SHA256SUMS"
 fi
done
# shaders recompiled above: their checksums too
if [ -f "$k/SHA256SUMS" ]; then
 (cd "$k" && while read -r h f; do case "$f" in *spv/*) n=$(sha256sum "$f" | cut -d' ' -f1); [ "$n" = "$h" ] || sed -i "s|^$h  $f\$|$n  $f|" SHA256SUMS;; esac; done < SHA256SUMS)
fi
for tt in $TESTS_TO_RUN; do t=${tt%%:*}; a=${tt#*:}; [ "$a" = "$tt" ] && a= || a=$(echo "$a" | tr , ' ')
 timeout ${SHIM_TIMEOUT:-120} env ${DBG:-} LD_PRELOAD="$shim${PRELOAD:+:$PRELOAD}" "$k/$t" "$k/libvulkan_broadcom.so" "$k/spv" $a > "$HOME/$t.out" 2>"$HOME/$t.err" && echo "SHIMTEST $t rc=0 $(tail -n 1 "$HOME/$t.out")" || echo "SHIMTEST $t rc=$? $(cat "$HOME/$t.err" "$HOME/$t.out" | tail -n 6 | tr '\n' ' ' | cut -c1-800)"
  grep -E "^COMPILE.*FAILED|^TRY|^FAIL " "$HOME/$t.out" | tail -n 4 || :
  [ "$SHOWERR" = 1 ] && { echo "--- $t stderr"; head -c ${ERRMAX:-20000} "$HOME/$t.err"; }
done
IN

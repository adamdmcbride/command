# Runs inside the M5 Lima guest (builder/guest). Private namespace, tmpfs, no GPU device.
# Pi 5 Vulkan Video lane (copied from the vk14 lane's vk14.sh): clean Mesa 5040b58efe + Pi5-next.patch
# (strict) + the patches named in $R/series, in order. STACK=1 first applies the vk14 lane's series
# copied from its branch by sync-m5.sh into $R/vk14 (SERIES=series-vk14 then names our patch rebased on it) to check that this lane stacks on theirs. Builds GL + Vulkan, runs the capability dump (vkdump) under the V3D no-device shim,
# then the offline checks (tests.sh T1..T5). Outputs to $R/$run.
#   RUN=name  EXPORT=1 (also write the patched source tree)  TESTS=0 (skip tests.sh)  GEN=1 (keep generated headers)
#   TOOLS="a.c b.cpp" extra programs from $R/tools compiled against the tree and kept in $R/$run/kit
set -euo pipefail
umask 077
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx
R=$PWD/claude-vkvideo; run=${RUN:-v1}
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
# --- Pi5-next, strictly, then this lane's stack
echo "d9fc6f7ad0c43cb73d40b1c1f02b77ec956f6275aae8eef49d86aafec4500cf0  $R/Pi5-next.patch" | sha256sum -c -
git -C mesa-main apply --check --whitespace=error-all "$R/Pi5-next.patch"
git -C mesa-main apply --whitespace=error-all "$R/Pi5-next.patch"; echo Pi5-next.patch >> "$log/applied"
G="git -C mesa-main -c user.name=vkvideo -c user.email=vkvideo@localhost"
$G add -A >/dev/null; base=$($G write-tree)  # no commit: the version string must stay git-5040b58efe
if test "${EXPORT:-0}" = 1; then $G archive --format=tar "$base" | zstd -q -10 -o "$log/next-src.tar.zst"; fi
if test "${STACK:-0}" = 1; then
 while read -r n; do case "$n" in ''|\#*) continue;; esac
  git -C mesa-main apply --whitespace=error-all "$R/vk14/patches/$n"; echo "vk14/$n" >> "$log/applied"
 done < "$R/vk14/series"
fi
SERIES=$R/${SERIES:-series}
if test -e "$SERIES"; then
 while read -r n; do case "$n" in ''|\#*) continue;; esac
  git -C mesa-main apply --whitespace=error-all "$R/patches/$n"; echo "$n" >> "$log/applied"
  (cd "$R/patches"; sha256sum "$n") >> "$log/stack.sha"
 done < "$SERIES"
fi
$G add -A >/dev/null; $G diff --cached "$base" > "$log/stack.patch"; $G reset -q
cat "$log/applied" >&3
rebuild(){
 nice -n15 ninja -C mc-build-pf -j6 src/compiler/glsl/glsl_compiler src/gallium/targets/dri/libgallium-27.0.0-devel.so src/broadcom/vulkan/libvulkan_broadcom.so >"$log/$1.log" 2>&1||{ grep -E 'FAILED|error:|^ninja: error' "$log/$1.log"|cut -c1-300|head -30 >&3;exit 1; }
 sha256sum "$libpath" "$vkpath" |tee "$log/$1.sha" >&3
 grep -c 'warning:' "$log/$1.log" > "$log/$1.warnings" || :
}
rebuild build
# GEN=1: keep the generated headers and compile commands, for quick C++ syntax checks
if test "${GEN:-0}" = 1; then
 (cd mc-build-pf && find . -name '*.h' | tar -cf - -T - | zstd -q -o "$log/gen-headers.tar.zst"; cp compile_commands.json "$log/")
 echo "GEN saved $(du -h "$log/gen-headers.tar.zst" | cut -f1)" >&3
fi
nice -n15 ninja -j6 -C mc-build-pf src/egl/libEGL_mesa.so.0.0.0 src/gbm/libgbm.so.1.0.0 > "$log/egl.log" 2>&1 || { tail -5 "$log/egl.log";exit 2; }
# --- kit for the Pi (private use through VK_DRIVER_FILES / __EGL_VENDOR_LIBRARY_FILENAMES)
k="$log/kit"; mkdir "$k"; cp "$libpath" "$vkpath" mc-build-pf/src/egl/libEGL_mesa.so.0.0.0 mc-build-pf/src/gbm/libgbm.so.1.0.0 "$k"/
find mc-build-pf/src/gbm -name 'dri_gbm.so' -exec cp {} "$k"/ \;
# --- Vulkan capability dump under the no-device shim
inc=$z/mesa-main/include
python3 -I "$R/tools/gen_vkdump.py" mesa-main/src/vulkan/registry/vk.xml > "$z/vkdump_gen.h"
g++ -std=gnu++20 -O1 -g -Wall -Werror -Wno-unused-function -I"$inc" -I"$z" "$R/tools/vkdump.cpp" -ldl -o "$k/vkdump"
cp "$z/vkdump_gen.h" "$log/"
timeout -k 10 60 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" MESA_SHADER_CACHE_DISABLE=true "$k/vkdump" "$z/$vkpath" > "$log/vkdump.json" 2>"$log/vkdump.err" || { tail -8 "$log/vkdump.err" >&3; echo VKDUMP_FAILED >&3; }
timeout -k 10 60 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" MESA_SHADER_CACHE_DISABLE=true "$k/vkdump" "$z/$vkpath" --device > "$log/vkdump-device.json" 2>"$log/vkdump-device.err" || echo VKDUMP_DEVICE_FAILED >&3
# Video surface with the decoder faked (the shim has no V4L2 device)
timeout -k 10 60 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" MESA_SHADER_CACHE_DISABLE=true V3DV_VIDEO=fake "$k/vkdump" "$z/$vkpath" > "$log/vkdump-video.json" 2>"$log/vkdump-video.err" || echo VKDUMP_VIDEO_FAILED >&3
timeout -k 10 60 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" MESA_SHADER_CACHE_DISABLE=true V3DV_VIDEO=fake "$k/vkdump" "$z/$vkpath" --device > "$log/vkdump-video-device.json" 2>"$log/vkdump-video-device.err" || echo VKDUMP_VIDEO_DEVICE_FAILED >&3
python3 -I -c "import json,sys;d=json.load(open(sys.argv[1]));e=json.load(open(sys.argv[2]));print('VKDUMP_VIDEO exts',len(d['deviceExtensions']),[x for x in d['deviceExtensions'] if 'video' in str(x)],'createDeviceAllFeatures',e.get('createDeviceAllFeatures'))" "$log/vkdump-video.json" "$log/vkdump-video-device.json" >&3 || :
g++ -std=gnu++20 -O1 -g -Wall -Werror -I"$inc" "$R/tools/vkvideo-probe.cpp" -ldl -o "$k/vkvideo-probe"
timeout -k 10 60 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" MESA_SHADER_CACHE_DISABLE=true V3DV_VIDEO=fake "$k/vkvideo-probe" "$z/$vkpath" > "$log/probe.out" 2>"$log/probe.err" || :
cat "$log/probe.out" >&3; tail -5 "$log/probe.err" >&3
timeout -k 10 60 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" MESA_SHADER_CACHE_DISABLE=true "$k/vkvideo-probe" "$z/$vkpath" > "$log/probe-off.out" 2>&1 || :
echo "PROBE_WITHOUT_DECODER: $(tail -1 "$log/probe-off.out")" >&3
python3 -I -c "import json,sys;d=json.load(open(sys.argv[1]));e=json.load(open(sys.argv[2]));print('VKDUMP api',d['apiVersionString'],'exts',len(d['deviceExtensions']),'createDeviceAllFeatures',e.get('createDeviceAllFeatures'))" "$log/vkdump.json" "$log/vkdump-device.json" >&3 || :
# Same dump with the features that wait for GPU validation (V3DV_DESCRIPTOR_INDEXING=1)
timeout -k 10 60 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" MESA_SHADER_CACHE_DISABLE=true V3DV_DESCRIPTOR_INDEXING=1 "$k/vkdump" "$z/$vkpath" > "$log/vkdump-optin.json" 2>"$log/vkdump-optin.err" || echo VKDUMP_OPTIN_FAILED >&3
timeout -k 10 60 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" MESA_SHADER_CACHE_DISABLE=true V3DV_DESCRIPTOR_INDEXING=1 "$k/vkdump" "$z/$vkpath" --device > "$log/vkdump-optin-device.json" 2>"$log/vkdump-optin-device.err" || echo VKDUMP_OPTIN_DEVICE_FAILED >&3
python3 -I -c "import json,sys;d=json.load(open(sys.argv[1]));e=json.load(open(sys.argv[2]));print('VKDUMP_OPTIN exts',len(d['deviceExtensions']),'createDeviceAllFeatures',e.get('createDeviceAllFeatures'))" "$log/vkdump-optin.json" "$log/vkdump-optin-device.json" >&3 || :
mkdir -p "$k/spv"
for f in "$R"/tools/shaders/*; do
 n=$(basename "$f")
 case "$n" in
  # SPIR-V assembly for what GLSL cannot say; c_x.spvasm becomes c_x.comp.spv
  *.spvasm) spirv-as --target-env vulkan1.3 -o "$k/spv/${n%.spvasm}.comp.spv" "$f" > "$log/glslang.$n" 2>&1 || { echo "SHADER_FAILED $n: $(tail -3 "$log/glslang.$n"|tr '\n' ' ')" >&3; } ;;
  *) glslangValidator -V --target-env vulkan1.3 -o "$k/spv/$n.spv" "$f" > "$log/glslang.$n" 2>&1 || { echo "SHADER_FAILED $n: $(tail -3 "$log/glslang.$n"|tr '\n' ' ')" >&3; } ;;
 esac
done
for t in ${TOOLS:-}; do
 case "$t" in
  *.c) gcc -std=gnu11 -O1 -g -Wall -Wno-unused-function -I"$inc" -I"$z" "$R/tools/$t" -ldl -lm -o "$k/${t%.c}" >&3 2>&1 ;;
  *.cpp) g++ -std=c++17 -O1 -g -Wall -Wno-unused-function -I"$inc" -I"$z" "$R/tools/$t" -ldl -lm -o "$k/${t%.cpp}" >&3 2>&1 ;;
 esac
done
# The lane's tests use the shim of this tree (it honours MAP_FIXED for
# VK_EXT_map_memory_placed) when the build directory has it; T1/T2 and the dumps
# keep the reference shim.
shim="$p/libv3d_noop_drm_shim.so"
# The build directory has no drm-shim target (tools off), so build it the way
# src/drm-shim/meson.build does: device.c drm_shim.c v3d_noop.c + mesa_util.
m=mesa-main; b=mc-build-pf
sf=$(python3 - "$b" <<'PY'
import json, shlex, sys
for e in json.load(open(sys.argv[1] + "/compile_commands.json")):
    if e["file"].endswith("src/util/u_debug.c"):
        a = shlex.split(e["command"])[1:]
        out, skip = [], False
        for x in a:
            if skip: skip = False; continue
            if x in ("-o", "-MF", "-MQ", "-c"): skip = x != "-c"; continue
            if x.startswith(("-I", "-D", "-std", "-f", "-m")) and not x.startswith("-fvisibility"):
                out.append(x if not x.startswith("-I") or x.startswith("-I/") else "-I" + sys.argv[1] + "/" + x[2:])
        print(" ".join(shlex.quote(x) for x in out)); break
PY
)
if eval nice -n15 gcc -shared -fPIC -O1 -fvisibility=hidden $sf -o "$k/libv3d_noop_drm_shim.so" \
   -I$m/include -I$m/src -I$b/src $(pkg-config --cflags libdrm) \
   $m/src/drm-shim/device.c $m/src/drm-shim/drm_shim.c $m/src/broadcom/drm-shim/v3d_noop.c \
   $b/src/util/libmesa_util.a $b/src/util/libmesa_util_simd.a -lstdc++ \
   $(pkg-config --libs libdrm) -lz -lzstd -ldl -lpthread -lm > "$log/shim.log" 2>&1; then
 shim="$k/libv3d_noop_drm_shim.so"; echo "SHIM tree" >&3
else echo "SHIM reference ($(tail -1 "$log/shim.log"|cut -c1-120))" >&3; fi
for t in ${SHIMTESTS:-}; do # name:args, run under the no-device shim
 n=${t%%:*}; a=${t#*:}; test "$a" = "$t" && a=
 timeout -k 10 120 env LD_PRELOAD="$shim" MESA_SHADER_CACHE_DISABLE=true "$k/$n" "$z/$vkpath" "$k/spv" $a > "$log/$n.out" 2>"$log/$n.err" && echo "SHIMTEST $n rc=0 $(tail -1 "$log/$n.out"|cut -c1-160)" >&3 || echo "SHIMTEST $n rc=$? $(tail -2 "$log/$n.err"|tr '\n' ' '|cut -c1-300)" >&3
done
(cd "$k"; find . -type f ! -name SHA256SUMS | sort | xargs sha256sum > SHA256SUMS)
# --- GL capability check, as combine.sh does
mkdir loader
ln -s "$p/libexpat.so.1.11.2" loader/libexpat.so.1
ln -s "$z/$libpath" "loader/${libpath##*/}"
path="$z/loader:$z/mc-build-pf/src/gbm:$z/mc-build-pf/src/egl"
echo '{"file_format_version":"1.0.0","ICD":{"library_path":"libEGL_mesa.so.0"}}' >"$z/vendor.json"
export __EGL_VENDOR_LIBRARY_FILENAMES="$z/vendor.json" MESA_SHADER_CACHE_DISABLE=true
timeout -k 10 60 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" LD_LIBRARY_PATH="$path" "$orig/loader1/limits" >"$log/gl.caps" 2>"$log/gl.capserr" || { tail -6 "$log/gl.capserr"; echo CAPS_FAILED; }
grep -E 'VERSION' "$log/gl.caps" | head -4 >&3 || :
if test "${TESTS:-1}" = 1 && test -e "$R/tests.sh"; then source "$R/tests.sh"; fi
echo DONE >&3
IN

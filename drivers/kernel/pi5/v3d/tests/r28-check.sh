#!/bin/bash
# r28 check for the v3d kernel series (components/pi5/kernel/v3d) with the perf lane's Mesa d17 (perf 0001-0006).
# Pi only. Run it under the GPU lock, as one job:
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 ~/claude-perf/r28/r28-check.sh
# About 2-3 minutes. Every step has its own timeout -k. It stops at the first new "Resetting GPU" in the kernel log
# (exit 3, STOP file in the run folder). Exit 1 if a check fails, 0 if all pass. Results: ~/claude-perf/runs/r28-<time>/.
# Steps: v3d_uapi_test (tfu-ccol, priority incl. same-fd overtake, throttle); EGL and Vulkan priority checks with
# d17; a TFU/CSD smoke (Vulkan fill through TFU CCOL, sgdvk compute on d17 and prefix-next); 0005 timing (GL flood,
# 3 runs each on d17 and prefix-next). FORCE=1 runs on a kernel other than r28; FORCE=1 FLOOD_ONLY=1 gives the r26
# "before" numbers for the 0005 timing.
set -u
C=$HOME/claude-perf; D=$C/r28; P=$C/pfx-d17; SYS=/opt/command-os/mesa-command/lib
O=$C/runs/r28-$(uname -r | grep -o 'r[0-9]*$')-$(date +%m%d-%H%M); mkdir -p "$O"; exec > >(tee "$O/log") 2>&1
H=$(mktemp -d); trap 'rm -rf "$H"' EXIT
# R-0684: a terminal on the Pi screen follows this run (outside the work itself; no-op without KDE).
[ -x "$C/tests/show.sh" ] && "$C/tests/show.sh" "$O/log" $$ r28-check >/dev/null 2>&1
resets() { { dmesg 2>/dev/null || journalctl -k -b --no-pager 2>/dev/null; } | grep -c "Resetting GPU"; }
state() { printf 'temp %s mC, v3d %s\n' "$(cat /sys/class/thermal/thermal_zone0/temp)" "$(vcgencmd measure_clock v3d 2>/dev/null || echo ?)"; }
R0=$(resets); FAIL=0
echo "r28-check $(date -Is) kernel $(uname -r) resets-at-start $R0"; state
case "$(uname -r)" in *-r28) ;; *) [ "${FORCE:-0}" = 1 ] || { echo "not r28 (set FORCE=1 to run anyway)"; exit 2; } ;; esac
for f in v3d_uapi_test r28check sgdvk sgdvk.spv; do [ -e "$D/$f" ] || { echo "missing $D/$f"; exit 2; }; done
[ -e "$P/lib/libvulkan_broadcom.so" ] || { echo "missing $P (mkpfx.sh d17)"; exit 2; }
sed "s#\"library_path\": *\"[^\"]*\"#\"library_path\": \"$P/lib/libvulkan_broadcom.so\"#" \
  "$P/share/vulkan/icd.d/broadcom_icd.aarch64.json" > "$H/d17.json"
sed "s#\"library_path\": *\"[^\"]*\"#\"library_path\": \"$SYS/libvulkan_broadcom.so\"#" \
  "$P/share/vulkan/icd.d/broadcom_icd.aarch64.json" > "$H/sys.json"
egl() { local l=$1; printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/libEGL_mesa.so.0"}}\n' "$l" > "$H/egl-$2.json"; }
egl "$P/lib" d17; egl "$SYS" sys
GL_D17="HOME=$H MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$H/egl-d17.json LD_LIBRARY_PATH=$P/lib GBM_BACKENDS_PATH=$P/lib/gbm"
GL_SYS="HOME=$H MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$H/egl-sys.json LD_LIBRARY_PATH=$SYS GBM_BACKENDS_PATH=$SYS/gbm"
VK_D17="HOME=$H MESA_SHADER_CACHE_DISABLE=true VK_DRIVER_FILES=$H/d17.json"
VK_SYS="HOME=$H MESA_SHADER_CACHE_DISABLE=true VK_DRIVER_FILES=$H/sys.json"

# step NAME SECONDS ENV CMD...: runs CMD with timeout -k, then stops the whole check on a new GPU reset.
step() {
  local n=$1 t=$2 e=$3; shift 3
  echo "== $n"
  env $e timeout -k 5 "$t" "$@"; local rc=$?
  [ $rc = 0 ] || { echo "STEP $n rc=$rc"; FAIL=1; }
  local r; r=$(resets)
  if [ "$r" -gt "$R0" ]; then
    echo "STOP: $((r - R0)) new GPU reset(s) after step $n"; { dmesg -T 2>/dev/null || journalctl -k -b --no-pager; } | grep -i v3d | tail -20
    echo "$n" > "$O/STOP"; exit 3
  fi
}

if [ "${FLOOD_ONLY:-0}" != 1 ]; then
step uapi 300 "HOME=$H" "$D/v3d_uapi_test"
step exts 60 "$VK_D17" sh -c 'vulkaninfo 2>/dev/null | grep -E "global_priority|globalPriorityQuery" | sort -u'
step egl-exts 60 "$GL_D17" sh -c 'eglinfo -p gbm 2>/dev/null | grep -oE "EGL_IMG_context_priority" | sort -u; true'
step egl-prio 60 "$GL_D17" "$D/r28check" egl-prio
step vk-prio 60 "$VK_D17" "$D/r28check" vk-prio
for k in d17 sys; do
  v=VK_${k^^}
  for L in 9 64; do
    step "csd-$k-L$L" 60 "${!v}" sh -c "o=\$(\"$D/sgdvk\" \"$D/sgdvk.spv\" $L 1000 2>&1 | tail -1); echo \"\$o\"; case \"\$o\" in *'bad_lid=0 bad_gid=0 bad_count=0'*) echo 'CHECK csd: PASS'; exit 0;; *) echo 'CHECK csd: FAIL'; exit 1;; esac"
  done
done
fi
for i in 1 2 3; do
  for k in d17 sys; do v=GL_${k^^}; state; step "flood-$k-$i" 120 "${!v}" "$D/r28check" flood 800; done
done
state; echo "resets at end $(resets) (start $R0)"
echo "SUMMARY: $(grep -c ': PASS' "$O/log") PASS, $(grep -c ': FAIL' "$O/log") FAIL, $(grep -c ': SKIP' "$O/log") SKIP, step failures $FAIL"
grep -q ': FAIL' "$O/log" && exit 1
exit $FAIL

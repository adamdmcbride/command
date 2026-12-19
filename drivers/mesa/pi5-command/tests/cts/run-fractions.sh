#!/usr/bin/env bash
# Run Vulkan CTS 1.4.7.2 vk-default fractions on the Pi 5 against one private
# V3DV build, resuming after crashes. Run on the Pi as the desktop user.
#
#   run-fractions.sh ROOT FRACTION...
#
# ROOT holds bin/{libvulkan.so.1,libvulkan_broadcom.so,icd.json,libgallium-27.0.0-devel.so} and
# suite/{deqp-vk,vk-default.txt,vk-default/,vk-fraction-mandatory-tests.txt,vulkan}.
# Results go to ROOT/runs/fNN: cases.txt (enumerated), part-K.qpa, part-K.std{out,err},
# crashes.txt, dmesg.txt, DONE. A finished fraction (DONE present) is skipped.
#
# Each fraction is enumerated with the official fraction arguments, then executed
# from that explicit list inside a private kwin_wayland --virtual plus its own Xwayland,
# so Wayland, XCB, Xlib and headless WSI cases have a display. When deqp-vk dies,
# the case it was running is recorded as Crash and the run continues after it.
# Diagnostics on stderr are kept, never a stop condition. The fan is held at
# maximum while the GPU works and returned to automatic control on exit.
set -euo pipefail
root=$(cd "$1" && pwd); shift
suite=$root/suite; bin=$root/bin
zone=/sys/class/thermal/thermal_zone0; cool=/sys/class/thermal/cooling_device0
temp(){ echo $(( $(cat $zone/temp) / 1000 )); }
# The pwm-fan cooling device has states 0-4 (state 4 = PWM 255). Hold the top state
# under the user_space governor while the GPU works; step_wise is the boot default.
fan_max(){ sudo -n sh -c "echo user_space >$zone/policy; echo 4 >$cool/cur_state"; }
fan_auto(){ sudo -n sh -c "echo step_wise >$zone/policy" || true; }
trap fan_auto EXIT
gfx=/opt/command-os/graphics/current; gfx_real=$(readlink -f "$gfx")
export VK_DRIVER_FILES=$bin/icd.json LD_LIBRARY_PATH=$bin
unset VK_ICD_FILENAMES VK_ADD_DRIVER_FILES VK_INSTANCE_LAYERS MESA_VK_VERSION_OVERRIDE
common=(--deqp-log-images=disable --deqp-log-shader-sources=disable
        --deqp-watchdog=enable --deqp-terminate-on-device-lost=enable)

log(){ echo "$(date -u +%FT%TZ) $*" | tee -a "$root/runs/run.log"; }

for f in "$@"; do
  out=$root/runs/$(printf f%02d "$f"); mkdir -p "$out"
  if [ -e "$out/DONE" ]; then log "f$f already done"; continue; fi
  cd "$suite"
  if [ ! -s "$out/cases.txt" ]; then
    ./deqp-vk --deqp-runmode=stdout-caselist --deqp-caselist-file=vk-default.txt \
      --deqp-fraction="$f,16" --deqp-fraction-mandatory-caselist-file=vk-fraction-mandatory-tests.txt \
      2>/dev/null | sed -n 's/^TEST: //p' >"$out/cases.tmp"
    mv "$out/cases.tmp" "$out/cases.txt"
  fi
  total=$(wc -l <"$out/cases.txt"); log "f$f enumerated $total cases"
  fan_max; stuck=0
  while :; do
    # Position = cases already finished or recorded as crashed across all parts.
    done_n=$(find "$out" -maxdepth 1 -name "part-*.qpa" -exec cat {} + | grep -a -c "^#endTestCaseResult" || true); done_n=${done_n:-0}
    crash_n=0; [ -f "$out/crashes.txt" ] && crash_n=$(wc -l <"$out/crashes.txt")
    pos=$((done_n + crash_n))
    if [ "$pos" -ge "$total" ]; then break; fi
    k=$(find "$out" -maxdepth 1 -name "part-*.sh" | wc -l)
    tail -n +"$((pos + 1))" "$out/cases.txt" >"$out/remaining.txt"
    while [ "$(temp)" -ge 80 ]; do log "f$f hot $(temp)C, waiting"; sleep 60; done
    before=$(sudo -n dmesg | wc -l)
    log "f$f part $k from case $((pos + 1))/$total temp $(temp)C"
    rc=0
    disp=$((70 + f))
    cat >"$out/part-$k.sh" <<WRAP
#!/bin/sh
# Private X server inside the private compositor, for XCB and Xlib cases.
Xwayland :$disp -noreset -nolisten tcp >'$out/part-$k.xwayland' 2>&1 &
xw=\$!
for i in \$(seq 100); do [ -S /tmp/.X11-unix/X$disp ] && break; sleep 0.1; done
export DISPLAY=:$disp
cd '$suite' && ./deqp-vk --deqp-caselist-file='$out/remaining.txt' \\
  --deqp-log-filename='$out/part-$k.qpa' --deqp-shadercache-filename='$out/shadercache.bin' ${common[*]}
rc=\$?; kill \$xw 2>/dev/null; exit \$rc
WRAP
    chmod 700 "$out/part-$k.sh"
    # The installed libgallium imports an Expat symbol the target lacks, so GBM in the
    # compositor and Xwayland falls back to software (no DRI3, no dmabuf). Bind the
    # gallium rebuilt against the target Expat over it for this process tree only.
    timeout 14h env __EGL_VENDOR_LIBRARY_FILENAMES="$gfx/share/glvnd/egl_vendor.d/50_mesa.json" \
      LIBGL_DRIVERS_PATH="$gfx/lib/dri" GBM_BACKENDS_PATH="$gfx/lib/gbm" LD_LIBRARY_PATH="$bin:$gfx/lib" \
      bwrap --dev-bind / / --ro-bind "$bin/libgallium-27.0.0-devel.so" "$gfx_real/lib/libgallium-27.0.0-devel.so" \
      --die-with-parent -- dbus-run-session kwin_wayland --virtual --width 1920 --height 1080 \
      --socket "cts-f$f" --exit-with-session "$out/part-$k.sh" \
      >"$out/part-$k.stdout" 2>"$out/part-$k.stderr" || rc=$?
    sudo -n dmesg | tail -n +"$((before + 1))" | grep -i -E 'v3d|gpu|oom' >>"$out/dmesg.txt" || true
    ended=$(grep -a -c '^#endTestCaseResult' "$out/part-$k.qpa" 2>/dev/null || true); ended=${ended:-0}
    log "f$f part $k exit $rc, $ended cases finished"
    if [ "$((pos + ended))" -ge "$total" ]; then break; fi
    # The process stopped early: the next listed case is the one it was running.
    victim=$(sed -n "$((ended + 1))p" "$out/remaining.txt")
    printf '%s\t%s\t%s\n' "$((pos + ended + 1))" "$rc" "$victim" >>"$out/crashes.txt"
    log "f$f crash at $victim (exit $rc)"
    # Three crashes in a row with no finished case between: stop everything for review.
    if [ "$ended" -eq 0 ]; then stuck=$((stuck + 1)); else stuck=0; fi
    if [ "$stuck" -ge 3 ]; then log "f$f three consecutive crashes, stopping"; exit 3; fi
    sleep 5
  done
  fan_auto
  touch "$out/DONE"; log "f$f done"
done
log "all requested fractions processed"

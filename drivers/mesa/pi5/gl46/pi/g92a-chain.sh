#!/bin/bash
# g92a (series-g92: g88 + 0071-0075 assert fixes), asserts on (b_ndebug=false): an assert shows as an abort, rc 134:
# probe (with the stencil group), then CTS tess-safe (742; hardware tessellation by default),
# compute (36), and the GL 4.0+ lists. dmesg is checked after every step: a new V3D reset stops
# the chain (RESET file). Lists through pi-cts.sh (private kwin + Xwayland). Under 19 minutes.
# Run as: flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD ./g92a-chain.sh
cd ~/claude-gl46; K=g92a/kit; o=$PWD/out-g92a; rm -rf $o; mkdir -p $o; t0=$(date +%s)
resets(){ sudo -n dmesg | grep -c "Resetting GPU"; }
r0=$(resets); echo "[start] $(date +%T) resets=$r0 $(command-fan-max status)" > $o/fan.txt
step(){ local n=$1; shift; "$@" > $o/$n.log 2>&1; local rc=$?; local r=$(resets)
  echo "[$n] rc=$rc $(date +%T) resets=$r $(command-fan-max status)" >> $o/fan.txt
  if [ "$r" != "$r0" ]; then sudo -n dmesg -T | grep "Resetting GPU" | tail -3 > $o/RESET; echo "RESET after $n" >> $o/RESET; echo done > $o/DONE; exit 3; fi; }
(cd $K; ln -sf libEGL_mesa.so.0.0.0 libEGL_mesa.so.0; ln -sf libgbm.so.1.0.0 libgbm.so.1; k=$PWD
 printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/libEGL_mesa.so.0"}}\n' "$k" > egl.json
 printf '{"file_format_version":"1.0.1","ICD":{"api_version":"1.4.370","library_arch":"64","library_path":"%s/libvulkan_broadcom.so"}}\n' "$k" > icd.json)
step probe ./pi-probe.sh $K $o/probe
for l in tess-safe compute pi-gl46-a pi-gl46-b pi-gl46-dsa pi-gl46-cull gl40-codex pi-gl46-fp64; do
  left=$(( 1080 - ($(date +%s) - t0) )); [ $left -gt 60 ] || { echo "[$l] not started (time)" >> $o/fan.txt; continue; }
  step cts-$l env LIMIT=$left ./pi-cts.sh gl $K lists/$l.txt $o/cts-$l
done
for d in $o/cts-*/; do l=$(basename $d)
  r=$(cat $d/part-*.qpa 2>/dev/null | awk '/^#beginTestCaseResult/{c=$2} /StatusCode=/{match($0,/StatusCode="[A-Za-z]*"/); print substr($0,RSTART+12,RLENGTH-13), c}')
  echo "$l: $(echo "$r" | awk '{print $1}' | sort | uniq -c | tr '\n' ' ')" >> $o/summary.txt
  echo "$r" | awk '$1!="Pass" && $1!="NotSupported"' | sed 's/^/  /' >> $o/summary.txt
done
echo "asserts: $(grep -rh "Assertion .* failed" $o 2>/dev/null | sed "s/^[^:]*: //" | sort | uniq -c | tr "\n" ";")" >> $o/summary.txt
echo done > $o/DONE

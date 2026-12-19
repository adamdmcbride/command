#!/bin/bash
# HDR astcve diagnosis on g75: debug context / plain / plain without glthread
cd ~/claude-gl46; kit=$PWD/g77/kit; o=$PWD/hdr-diag; mkdir -p $o/home
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > $o/egl.json
export HOME=$o/home __EGL_VENDOR_LIBRARY_FILENAMES=$o/egl.json LD_LIBRARY_PATH=$kit MESA_SHADER_CACHE_DISABLE=true
echo "fan $(cat /sys/class/thermal/cooling_device0/cur_state)/$(cat /sys/class/thermal/cooling_device0/max_state)"
for v in "debug" "NODEBUG=1" "NODEBUG=1 mesa_glthread=false"; do
  echo "== $v"; env $( [ "$v" = debug ] || echo $v ) timeout 120 ve/astcve-dbg ve/cases-hdr.bin 2> $o/err.txt | tail -2; sort $o/err.txt | uniq -c | head -4
done

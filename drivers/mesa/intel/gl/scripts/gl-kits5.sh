#!/bin/bash
# M5 guest: GL kits (GLES 1.1 on) for the shared-patch A/Bs, one per series, staged as gl64-<series>-stage:
#   series (lane), series-tex (+elk-runtime-texel-offset), series-tes (+elk-vec4-tes-payload),
#   series-mov (+elk-hsw-64bit-mov-indirect), series-gcm (series-tex + nir-gcm-pin-tex-offset).
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
python3 -c "import json; print([(o['name'], o['value']) for o in json.load(open('$W/gl64/meson-info/intro-buildoptions.json')) if o['name'] == 'gles1'])" 2>/dev/null || :
for S in ${SERIESLIST:-series series-tex series-tes series-mov series-gcm}; do
  SERIES=$S bash $L/apply-series.sh | tail -1
  JOBS=4 bash $L/build-gl.sh 2>&1 | grep -E "NINJA|FAILED|error" | head -5
  rm -rf $W/gl64-$S-stage; mv $W/gl64-stage $W/gl64-$S-stage
  echo "GLKIT $S done $(git -C $W/mesa log --oneline -1)"
done

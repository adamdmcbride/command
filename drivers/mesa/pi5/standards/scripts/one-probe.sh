#!/bin/bash
# one-probe.sh KITDIR BIN [args]: runs one probe against a private GL kit (caller holds the GPU lock).
set -u
kit=$(cd "$1" && pwd); shift; P=$HOME/claude-standards
t=$(mktemp -d /tmp/cstd-probe-XXXX); trap "rm -rf $t" EXIT
ln -s $kit/libEGL_mesa.so.0.0.0 $t/libEGL_mesa.so.0; ln -s $kit/libgallium-27.0.0-devel.so $t/; ln -s $kit/libgbm.so.1.0.0 $t/libgbm.so.1
printf "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"%s/libEGL_mesa.so.0\"}}\n" $t > $t/egl.json
timeout ${BOXT:-60} env HOME=$t MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$t/egl.json LD_LIBRARY_PATH=$t ${PENV:-} $P/bin/"$@"

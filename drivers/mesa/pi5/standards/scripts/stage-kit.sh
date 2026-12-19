#!/bin/bash
# This Mac: copies an M5 combine kit (work/claude-standards/RUN/kit-combined) to the Pi as
# ~/claude-standards/kit-NAME with egl.json/icd.json and the soname links. Copies only.
#   stage-kit.sh RUN NAME
set -euo pipefail
run=$1; name=$2; d=claude-standards/kit-$name
ssh m5 "cd ~/Developer/command-build/command-os/work/claude-standards/$run/kit-combined && tar cf - ." |
  ssh pi5-command "rm -rf ~/$d && mkdir -p ~/$d && cd ~/$d && tar xf - && sha256sum -c --quiet SHA256SUMS &&
    ln -s libEGL_mesa.so.0.0.0 libEGL_mesa.so.0 && ln -s libgbm.so.1.0.0 libgbm.so.1 &&
    printf '{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"%s/libEGL_mesa.so.0\"}}' \$PWD > egl.json &&
    printf '{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"%s/libvulkan_broadcom.so\",\"api_version\":\"1.4.370\"}}' \$PWD > icd.json &&
    echo staged \$PWD"

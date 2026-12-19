#!/bin/bash
# This Mac: copies an M5 vkvideo kit (work/claude-vkvideo/RUN/kit) to the Pi as
# ~/claude-vkvideo/kit-RUN with icd.json. Copies only.
#   stage-kit.sh RUN
set -euo pipefail
run=$1; d=claude-vkvideo/kit-$run
ssh m5 "cd ~/Developer/command-build/command-os/work/claude-vkvideo/$run/kit && tar cf - ." |
  ssh pi5-command "rm -rf ~/$d && mkdir -p ~/$d && cd ~/$d && tar xf - && sha256sum -c --quiet SHA256SUMS &&
    printf '{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"%s/libvulkan_broadcom.so\",\"api_version\":\"1.4.370\"}}' \$PWD > icd.json &&
    echo staged \$PWD"

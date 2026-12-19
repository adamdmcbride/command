#!/bin/bash
# Install the staged vk14 driver side by side on the Pi (never touches the system or mesa27 prefix).
set -euo pipefail
stage=${1:?stage dir (…/stage)}; host=${2:-pi5-command}
tar -C "$stage/opt/command-os" -czf - mesa-vk14 | ssh "$host" 'sudo mkdir -p /opt/command-os && sudo tar xzf - -C /opt/command-os &&
  sudo sed -i "s/\"api_version\": \"1.3.363\"/\"api_version\": \"1.4.363\"/" /opt/command-os/mesa-vk14/share/vulkan/icd.d/broadcom_icd.aarch64.json'

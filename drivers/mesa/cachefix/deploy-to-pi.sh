#!/bin/bash
# Install the staged cachefix driver side by side on the Pi (never touches mesa27 or the system).
set -euo pipefail
stage=${1:?stage dir (…/stage)}; host=${2:-pi5-command}
tar -C "$stage/opt/command-os" -czf - mesa27-cachefix | ssh "$host" 'sudo mkdir -p /opt/command-os && sudo tar xzf - -C /opt/command-os'

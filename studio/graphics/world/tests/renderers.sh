#!/bin/bash
# tests/renderers.sh [example ...] [only=NAME]
set -eu
cd "$(dirname "$0")/.."
echo "Studio One/Vulkan only. Mobile/Metal, Compatibility/OpenGL and Forward+/Vulkan untested." >&2
if [[ $# == 0 ]]; then set -- crowd plants ground icons fog; fi
exec tests/gpu.sh share --script res://tests/pictures.gd -- "$@" out=res://out/one-vulkan

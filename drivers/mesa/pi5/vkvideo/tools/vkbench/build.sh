#!/bin/bash
# Pi: builds vkbench and its SPIR-V in place (system g++, glslc and Vulkan loader; no installs).
set -euo pipefail
cd "$(dirname "$0")"
for s in fma imad copy tmu mc8; do glslc --target-env=vulkan1.1 -O $s.comp -o $s.spv; done
g++ -O2 -std=c++17 -Wall -o vkbench vkbench.cpp -lvulkan
echo BUILT

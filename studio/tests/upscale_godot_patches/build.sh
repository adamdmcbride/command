#!/bin/bash
# claude-upgp: build the pinned Studio Godot (mac overlay + two patches) as kit.sh's mac engine() does, plus tests=yes, no Studio module.
set -u
CB=$HOME/Developer/command-build; J=$CB/claude-upgp-job; G=$CB/claude-upgp-godot
export PATH=$CB/venv/bin:/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin
rm -f $J/build.verdict
OFF="astcenc betsy bmp camera csg cvtt gridmap jsonrpc lightmapper_rd mobile_vr mono msdfgen objectdb_profiler openxr tga theora tinyexr upnp vhacd visionos_xr webrtc webxr xatlas_unwrap godot_physics_3d"
$CB/gpu-turn.sh quiet claude-upgp >/dev/null 2>&1
$CB/build-lock.sh take claude-upgp
trap '$CB/build-lock.sh release claude-upgp' EXIT
cd $G
start=$(date +%s)
nice -n 10 scons -j9 platform=macos target=template_debug vulkan=yes use_volk=yes etcpak_export_templates=yes tests=yes \
  arch=arm64 optimize=speed lto=none debug_symbols=no verbose=no opengl3=no angle=no accesskit=no disable_xr=yes \
  disable_path_overrides=no module_text_server_fb_enabled=no $(for m in $OFF; do echo module_${m}_enabled=no; done) \
  > $J/build.log 2>&1
rc=$?
bin=$(ls -t bin/godot.macos.template_debug.arm64* 2>/dev/null | head -1)
echo "UPGP_BUILD rc=$rc secs=$(( $(date +%s) - start )) bin=$bin errors=$(grep -c 'error:' $J/build.log)" > $J/build.verdict

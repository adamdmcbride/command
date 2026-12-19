#!/bin/bash
# Pi, inside pi.sh's lock: does Godot (~/claude-pi/bin/godot) start Forward+ on
# this lane's kit? One empty 3D scene, 90 frames; the system driver is the control.
#   godot-fplus.sh RUN
set -u
K=${1:-v62}; P=$(mktemp -d); H=$(mktemp -d)
cat > $P/project.godot <<'G'
config_version=5
[application]
config/name="fplus"
run/main_scene="res://main.tscn"
[rendering]
renderer/rendering_method="forward_plus"
G
printf '[gd_scene format=3]\n\n[node name="Main" type="Node3D"]\n' > $P/main.tscn
G=$HOME/claude-pi/bin/godot
# clients only connect to KDE: a private runtime dir, never the session's /run/command-kde
mkdir -p $H/rt; chmod 700 $H/rt
for d in kit system; do
  if [ $d = kit ]; then E="VK_DRIVER_FILES=$HOME/claude-vk14/$K/icd.json"; else E="X=1"; fi
  env $E HOME=$H MESA_SHADER_CACHE_DISABLE=true XDG_RUNTIME_DIR=$H/rt DISPLAY=:0 timeout -k 5 120 \
    $G --rendering-driver vulkan --rendering-method forward_plus --path $P --quit-after 90 > $H/$d.log 2>&1
  echo "FPLUS $d rc=$? $(grep -E 'Vulkan [0-9]|textures per stage|Mobile|Forward' $H/$d.log | tr '\n' ' ' | cut -c1-400)"
  tail -n 12 $H/$d.log | cut -c1-200 | sed "s/^/FPLUS $d log: /"
done
rm -rf $P $H

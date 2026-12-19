#!/bin/bash
# A model file that changes while the game runs changes in the game.
cd "$(dirname "$0")/.." || exit 1
T=$(mktemp -d); trap 'dist/ces stop "{\"project\":\"$T/g\"}" >/dev/null 2>&1; rm -rf "$T"' EXIT
dist/ces new_game "{\"project\":\"$T/g\",\"name\":\"Renew\"}" >/dev/null && mkdir -p "$T/g/models"
python3 - "$T" <<'P'
import json, struct, sys
def box(path, s):
    v = [(x*s, y*s, 0) for x, y in ((0,0),(1,0),(0,1))]
    b = b"".join(struct.pack("<3f", *p) for p in v)
    j = json.dumps({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0,"name":"Thing"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[s,s,0]}],"bufferViews":[{"buffer":0,"byteLength":36}],"buffers":[{"byteLength":36}]}).encode()
    j += b" " * (-len(j) % 4)
    open(path, "wb").write(b"glTF" + struct.pack("<II", 2, 28 + len(j) + 36) + struct.pack("<I", len(j)) + b"JSON" + j + struct.pack("<I", 36) + b"BIN\0" + b)
box(sys.argv[1] + "/g/models/a.glb", 1); box(sys.argv[1] + "/g/other", 5)
P
cat > "$T/g/main.gd" <<G
extends Node
func _ready() -> void:
	add_child(preload("res://models/a.glb").instantiate())
func other() -> void:
	DirAccess.copy_absolute("res://other", "res://models/a.glb")
func wide() -> float:
	return (find_children("*", "MeshInstance3D", true, false)[0] as MeshInstance3D).mesh.get_aabb().size.x
G
printf '[gd_scene load_steps=2 format=3]\n[ext_resource type="Script" path="res://main.gd" id="1"]\n[node name="Main" type="Node"]\nscript = ExtResource("1")\n' > "$T/g/main.tscn"
sed -i '' 's#^run/main_scene=.*#run/main_scene="res://main.tscn"#' "$T/g/project.godot"
sleep 1.1 # (a file tells when it was written to the second)
dist/ces play "{\"project\":\"$T/g\",\"headless\":true,\"steps\":[{\"wait\":5},{\"expect\":\"wide() == 1.0\"},
  {\"eval\":\"other()\"},{\"wait\":70},{\"expect\":\"wide() == 5.0\"}]}"

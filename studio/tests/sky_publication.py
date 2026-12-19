"""Check outputs of independent clean Skirmish panorama export attempts."""
from pathlib import Path
import json
import runpy
import sys

Pck = runpy.run_path(str(Path(__file__).resolve().parents[2] / "tools/macos-game/check_pack.py"))["Pck"]


def verify_failure(code, output, project):
    if not code or "res://main.tscn needs res://sky.svg" not in output:
        raise ValueError("missing texture was not diagnosed")
    if not project.is_dir() or any((project / "build").rglob("*.pck")):
        raise ValueError("missing project or broken pack published")


def verify_success(path):
    pack = Pck(path)
    names = set(pack.namelist())
    if not {"main.tscn", "sky.svg.import"} <= names or b"res://sky.svg" not in pack.read("main.tscn"):
        raise ValueError("panorama scene or import note missing")
    remap = False
    for line in pack.read("sky.svg.import").decode().splitlines():
        line = line.strip()
        if line.startswith("["):
            remap = line == "[remap]"
            continue
        key, _, value = line.partition("=")
        key = key.strip()
        if remap and (key == "path" or key.startswith("path.")):
            target = json.loads(value.strip())
            if target.startswith("res://.godot/imported/sky.svg-") and target[6:] in names and pack.read(target[6:]):
                return target
            if key == "path":
                break
    raise ValueError("no packed sky import destination")


if __name__ == "__main__":
    print(verify_success(Path(sys.argv[1])))

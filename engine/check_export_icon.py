"""Run a real private Windows export from the studio directory on a Mac.

With COMMAND_ENGINE unset, set COMMAND_KITS to the absolute private parent of
windows/ and pass the reviewed Studio app executable and a PNG as arguments
to python3 -B engine/check_export_icon.py. The caller must verify the executable
before invoking this script. The exporter needs compile-time Windows player
pins and the pinned Dozen pair. See engine/WINDOWS_DOZEN.md. This checks only
the original icon and import entry in the temporary pack.
"""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def check(tools: Path, icon: Path):
    image = icon.read_bytes()
    if not image.startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError("expected a PNG window icon")
    with TemporaryDirectory() as folder:
        project = Path(folder).resolve()
        (project / "ui").mkdir()
        (project / "ui/window.png").write_bytes(image)
        (project / "main.tscn").write_text('[gd_scene format=3]\n[node name="Main" type="Node"]\n')
        (project / "project.godot").write_text(
            'config_version=5\n[application]\nconfig/name="IconCheck"\n'
            'run/main_scene="res://main.tscn"\nconfig/icon="res://ui/window.png"\n'
        )
        subprocess.run([tools, "build", json.dumps({"project": str(project), "kind": "windows"})], check=True)
        pack = (project / "build/windows/IconCheck/IconCheck.pck").read_bytes()
        if image not in pack or b"ui/window.png.import" not in pack:
            raise RuntimeError("export needs both the original window icon and the imported resource")


if __name__ == "__main__":
    check(Path(sys.argv[1]).resolve(), Path(sys.argv[2]))

"""Exercise prepared Windows export with a real private kit and cooked PCK."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import zipfile


def check(tools: Path, source: Path):
    data = source.read_bytes()
    assert data.startswith(b"GDPC")
    digest = hashlib.sha256(data).hexdigest()
    with TemporaryDirectory() as d:
        project = Path(d).resolve()
        (project / "project.godot").write_text('config_version=5\n[application]\nconfig/name="Packed"\n')
        cooked = project / ".command/windows.pck"
        cooked.parent.mkdir()
        archive = project / "build/windows/Packed.zip"

        def run(kind, pin, expect):
            args = dict(project=str(project), kind=kind, windows_pack_sha256=pin)
            result = subprocess.run([tools, "build", json.dumps(args)], capture_output=True, text=True)
            output = result.stdout + result.stderr
            if expect:
                assert result.returncode and expect in output and not archive.exists(), output
            else:
                assert not result.returncode, output

        run("all", digest, "requires kind windows")
        run("windows", digest, "windows.pck")
        cooked.write_bytes(b"bad!")
        run("windows", hashlib.sha256(b"bad!").hexdigest(), "expected a Godot PCK")
        cooked.write_bytes(data)
        run("windows", "0" * 64, "Windows PCK mismatch")
        run("windows", digest, "")
        with zipfile.ZipFile(archive) as z:
            assert z.read("Packed/Packed.pck") == data
            for path in ("Packed.exe", "dzn/dzn_icd.json", "dzn/vulkan_dzn.dll"):
                assert z.read("Packed/" + path) == (archive.parent / "Packed" / path).read_bytes()
        print("prepared PCK and Windows kit verified", digest)


if __name__ == "__main__":
    check(Path(sys.argv[1]).resolve(), Path(sys.argv[2]))

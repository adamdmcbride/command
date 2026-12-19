"""Build serially, keep only the portable packs and source manifests."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from make import make


def run(command, home):
    result = subprocess.run(command, env=dict(os.environ, HOME=str(home)), cwd=home,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60)
    if result.returncode or "ERROR:" in result.stdout or "SCRIPT ERROR" in result.stdout:
        raise RuntimeError(result.stdout)
    return result.stdout


def check(full):
    label = "full" if full else "base"
    with tempfile.TemporaryDirectory() as tmp:
        home = Path(tmp).resolve()
        project = home / "game"
        make(project, full)
        manifest = (project / "tree.json").read_bytes()
        tree = json.loads(manifest)
        for entry in tree["variants"].values():
            path = project / entry["path"][6:]
            os.utime(path, (1700000000, 1700000000))
            assert hashlib.sha256(path.read_bytes()).hexdigest() == entry["sha256"]
        run([ces, "build", json.dumps({"project": str(project)})], home)
        contents = project / "build/Pine.app/Contents"
        pack = (contents / "Resources/Pine.pck").read_bytes()
        assert (b"near.json" in pack) == full and (b"far.png.import" in pack) == full
        for key in ("base", "near", "far"):
            log = run([contents / "MacOS/Pine", "--headless", "--quit-after", "3", "--", key], home)
            assert f"PINE {key} -> {key if full else 'base'}" in log, log
        print(label, len(pack), hashlib.sha256(pack).hexdigest(), "loaded base near far", flush=True)
        (out / (label + ".pck")).write_bytes(pack)
        (out / (label + ".json")).write_bytes(manifest)
        return tree


if len(sys.argv) != 2:
    sys.exit("usage: check.py OUTPUT_DIRECTORY")
selector = Path(__file__).resolve().parents[3] / "scripts/studio-runtime.py"
ces = Path(subprocess.check_output([sys.executable, "-B", selector], text=True, timeout=20).strip())
if not ces.is_absolute():
    sys.exit("no approved Studio runtime")
out = Path(sys.argv[1]).resolve()
out.mkdir(parents=True)
base = check(False)
full = check(True)
for key in ("id", "source_sha256", "bounds", "pivot", "units", "fallback"):
    assert base[key] == full[key]
assert base["variants"] == {"base": full["variants"]["base"]}

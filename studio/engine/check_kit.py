"""Check a local Mac runtime before export. No project, window or GPU required."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def inspect_help(text):
    text = re.sub(r"\x1b\[[0-9;]*m", "", text)
    version = re.search(r"Godot Engine v(\S+)", text)
    for line in text.splitlines():
        if line.lstrip().startswith("--display-driver "):
            mac = re.search(r'"macos"\s*\(([^)]*)\)', line)
            if mac and version:
                drivers = re.findall(r'"([^"]+)"', mac[1])
                if drivers:
                    return version[1], drivers
    raise ValueError("cannot identify Godot version and macos display drivers")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--require", default="vulkan")
    args = parser.parse_args()
    try:
        selector = Path(__file__).resolve().parents[2] / "scripts/studio-runtime.py"
        runtime = Path(subprocess.check_output([sys.executable, "-B", selector], text=True, timeout=20).strip())
        if not runtime.is_absolute():
            raise ValueError("no approved Studio runtime")
        with tempfile.TemporaryDirectory() as home:
            result = subprocess.run([runtime, "--help"], cwd=home, env=dict(os.environ, HOME=home),
                                    capture_output=True, text=True, timeout=10, check=True)
        version, drivers = inspect_help(result.stdout + result.stderr)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(2, f"kit unknown: {error}\n")
    supported = args.require in drivers
    print(json.dumps(dict(runtime=str(runtime), version=version, macos=drivers,
                          required=args.require, advertised=supported)))
    return 0 if supported else 1


if __name__ == "__main__":
    raise SystemExit(main())

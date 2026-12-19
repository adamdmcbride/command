"""Private kit staging only. The game pins the same pair before the first Vulkan instance."""
from pathlib import Path
import hashlib
import os
import re
import shutil
import sys
import tempfile

HEADER = Path(__file__).with_suffix(".h")
PINS = dict(zip(("dzn_icd.json", "vulkan_dzn.dll"), re.findall(
    r'(?:manifest|driver)_sha = "([0-9a-f]{64})"', HEADER.read_text())))
MARKER = b"CES_DOZEN_V1 refused:"


def stage(source, folder, programs):
    if len(PINS) != 2 or not programs:
        raise ValueError("missing Dozen kit inputs")
    for program in programs:
        data = program.read_bytes()
        if MARKER not in data or any(pin.encode() not in data for pin in PINS.values()):
            raise ValueError(f"{program} lacks the pinned Dozen bootstrap")
    if not source.is_dir() or source.is_symlink():
        raise ValueError("invalid Dozen directory")
    dest = folder / "dzn"
    if dest.exists() or dest.is_symlink():
        raise ValueError("refusing to replace a staged graphics kit")
    with tempfile.TemporaryDirectory(dir=folder) as tmp:
        payload = Path(tmp) / "dzn"
        payload.mkdir()
        for name, digest in PINS.items():
            src = source / name
            if src.is_symlink() or not src.is_file():
                raise ValueError(f"missing or redirected {src}")
            copy = payload / name
            shutil.copyfile(src, copy)
            if hashlib.sha256(copy.read_bytes()).hexdigest() != digest:
                raise ValueError(f"graphics digest mismatch for {name}")
        payload.rename(dest)
    return PINS


if __name__ == "__main__":
    root = Path(sys.argv[1])
    stage(Path(os.environ["COMMAND_WINDOWS_DZN_DIR"]), root, [root / "game.exe"])

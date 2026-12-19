#!/usr/bin/env python3
"""Fetches Intel's Open Image Denoise (Apache-2.0) for the editor's lightmap bakes: a download of about 51 MB that is
never part of a game or of the engine's own kit. Godot runs its `oidnDenoise` as a separate program.

    python3 misc/scripts/install_oidn.py FOLDER

Then set the editor setting filesystem/tools/oidn/oidn_denoise_path to the path it prints, and the project setting
rendering/lightmapping/denoising/denoiser to OIDN.
"""

if __name__ != "__main__":
    raise SystemExit(f'Utility script "{__file__}" should not be used as a module!')

import hashlib
import io
import os
import platform
import sys
import tarfile
import urllib.request
import zipfile

VERSION = "2.5.1"
# GitHub's own sha256 of each file of the release.
FILES = {
    ("Darwin", "arm64"): ("arm64.macos.tar.gz", "98e0aca8e7ab69e9f4f0191582a500fd8b0d9085d68662f18ab6469e934a6efd"),
    ("Darwin", "x86_64"): ("x86_64.macos.tar.gz", "a4341639005a33ce0d944bd7c771ce34de1465be7eb3189b7c3b5b0064429832"),
    ("Linux", "x86_64"): ("x86_64.linux.tar.gz", "743c3e2aff8c220d5d70fe6cb970fb3d36f2702d2693c61d1d148e404cf37cd6"),
    ("Windows", "AMD64"): ("x64.windows.zip", "f11f91bc072a5e3a564515724cb72ab8fcfbc445c84a84c197ff9b16cc01396f"),
}

if len(sys.argv) != 2:
    sys.exit(__doc__)
folder = os.path.abspath(sys.argv[1])
ending, sha256 = FILES.get((platform.system(), platform.machine()), ("", ""))
if not ending:
    sys.exit(f"There is no Open Image Denoise for {platform.system()} on {platform.machine()}.")
url = f"https://github.com/RenderKit/oidn/releases/download/v{VERSION}/oidn-{VERSION}.{ending}"
print(f"Downloading {url}")
with urllib.request.urlopen(url) as answer:
    data = answer.read()
if hashlib.sha256(data).hexdigest() != sha256:
    sys.exit("The download is not the file the release has; nothing was kept.")
print(f"{len(data) / 1e6:.1f} MB, as released.")


def wanted(name: str) -> bool:
    # The program, its libraries and their licences, without the manual, the headers and the tests.
    part = name.split("/")[1:]
    return (
        part[:2] in (["bin", "oidnDenoise"], ["bin", "oidnDenoise.exe"])
        or (part[:1] in (["lib"], ["bin"]) and (".dylib" in name or ".so" in name or name.endswith(".dll")))
        or (part[:1] == ["doc"] and name.endswith(".txt"))
    )


os.makedirs(folder, exist_ok=True)
if ending.endswith(".zip"):
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        archive.extractall(folder, [name for name in archive.namelist() if wanted(name)])
else:
    safely = {"filter": "data"} if hasattr(tarfile, "data_filter") else {}  # (older Pythons have none)
    with tarfile.open(fileobj=io.BytesIO(data)) as archive:
        archive.extractall(folder, [member for member in archive.getmembers() if wanted(member.name)], **safely)
root = os.path.join(folder, f"oidn-{VERSION}.{ending.removesuffix('.zip').removesuffix('.tar.gz')}")
size = sum(
    os.lstat(os.path.join(at, name)).st_size
    for at, _, names in os.walk(root)
    for name in names
    if not os.path.islink(os.path.join(at, name))
)
program = os.path.join(root, "bin", "oidnDenoise" + (".exe" if ending.endswith(".zip") else ""))
print(f"{size / 1e6:.1f} MB on the disk. Set filesystem/tools/oidn/oidn_denoise_path to:\n{program}")

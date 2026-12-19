#!/usr/bin/env python3
"""Reconstruct the Valve source package's ARM build tree, including its pinned subprojects."""
import argparse
import concurrent.futures
import hashlib
from pathlib import Path
import shutil
import subprocess

GAMESCOPE = "ad2763da1c48860f649abfe842a087188dcb6e20"
ARCHIVES = {
    "vkroots": ("Joshua-Ashton/vkroots", "37b77586e91f7ebee70380dcddd73bf01ae4acef1053e6be41d0485ede022422"),
    "reshade": ("Joshua-Ashton/reshade", "3aa6feda7773cc8ffa8fb012fe95e6207c776101e29198d0e0d34a0c5e339f6a"),
    "SPIRV-Headers": ("KhronosGroup/SPIRV-Headers", "90141b3f6261dba643fe546d56b4539e61fe40e307c5c3b9985ea9fa0622ac3f"),
}
WRAPS = {
    "stb": "af1a5bc352164740c1cc1354942b1c6b72eacb8a",
    "glm": "0af55ccecd98d4e5a8d1fad7de25ba429d60e863",
}


def unpack_git_tree(repo, commit, dest):
    dest.mkdir(parents=True, exist_ok=True)
    with subprocess.Popen(["git", f"--git-dir={repo}", "archive", commit], stdout=subprocess.PIPE) as source:
        subprocess.run(["tar", "-xf", "-", "-C", dest], stdin=source.stdout, check=True)
        if source.wait():
            raise RuntimeError(f"Failed to read Git archive {repo} at {commit}")


def prepare_module(base, dest, module):
    path, commit = module
    name = path.name
    if name in ("libdisplay-info", "openvr"):
        return  # SteamOS supplies libdisplay-info. The Pi build disables OpenVR.
    if (base / name).is_dir():
        unpack_git_tree(base / name, commit, dest / path)
        return
    repo, expected = ARCHIVES[name]
    archive = base.parent / f"{name}-{commit}.tar.gz"
    if not archive.is_file():
        url = f"https://codeload.github.com/{repo}/tar.gz/{commit}"
        subprocess.run(["curl", "-fsSL", "--retry", "2", url, "-o", archive], check=True)
    with archive.open("rb") as source:
        if hashlib.file_digest(source, "sha256").hexdigest() != expected:
            raise ValueError(f"Source hash differs for {archive}")
    subprocess.run(["tar", "xzf", archive, "--strip-components=1", "-C", dest / path], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="unpacked Valve package directory named gamescope")
    parser.add_argument("output", type=Path, help="new source directory")
    args = parser.parse_args()
    base, dest = args.package.resolve(), args.output.resolve()
    if dest.exists():
        parser.error("source output already exists")
    repo = base / "gamescope"
    unpack_git_tree(repo, GAMESCOPE, dest)
    listing = subprocess.check_output(["git", f"--git-dir={repo}", "ls-tree", "-r", GAMESCOPE], text=True)
    modules = []
    for line in listing.splitlines():
        if line.startswith("160000 commit "):
            obj, name = line.split("\t", 1)
            modules.append((Path(name), obj.split()[-1]))
    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:
        futures = [pool.submit(prepare_module, base, dest, module) for module in modules]
        for task in futures:
            task.result()
    for name, commit in WRAPS.items():
        sub = dest / "subprojects" / name
        unpack_git_tree(base / name, commit, sub)
        shutil.copytree(dest / "subprojects/packagefiles" / name, sub, dirs_exist_ok=True)


if __name__ == "__main__":
    main()

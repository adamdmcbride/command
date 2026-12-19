#!/usr/bin/env python3
"""Export the graphics drivers and libraries we built into one public folder (R-0702).

They live in Command OS (one source: its main branch and its driver lane branches) and in
~/Developer/haswell-graphics. This copies the publishable parts into OUT (the public studio
repository's drivers/ folder), read-only: no branch is changed. It leaves out what must not be
published: receipts and results (screenshots, host logs), ssh and network files, Valve's Steam
runtime material, old patch versions (pending/), agents' status notes. Machine paths become ~.
OUT/MANIFEST.json says which commit every part came from, so the copy can be re-made as the lanes move.

    python3 -I scripts/export_command_drivers.py OUT [--os ~/Developer/Command-OS] [--haswell ~/Developer/haswell-graphics]
"""
import argparse, io, json, os, re, subprocess, sys, tarfile
from pathlib import Path

# (what, Command OS ref, folder in it, place in OUT)
PARTS = [
    ("Command Mesa for the Pi 5 (V3DV 0001-0008, Vulkan 1.4, push descriptors, cache fixes, render-only WSI)", "main", "components/mesa/command", "mesa/pi5-command"),
    ("Earlier Pi Vulkan 1.4 series", "main", "components/mesa/vk14", "mesa/pi5-vk14-early"),
    ("Pipeline cache fix", "main", "components/mesa/cachefix", "mesa/cachefix"),
    ("Native DRM driver choice on Mesa 27 (not Zink)", "main", "components/mesa/deckard-27", "mesa/deckard-27"),
    ("Mesa notices", "main", "components/mesa/notices", "mesa/notices"),
    ("Mesa tests", "main", "components/mesa/tests", "mesa/tests"),
    ("Ray queries for V3DV, NVK and Lavapipe; Vulkan compute layer", "main", "components/mesa/ray-query", "mesa/ray-query"),
    ("V3D GPU virtual memory (kernel and Mesa)", "main", "components/pi5/v3d-gpuvm", "kernel/v3d-gpuvm"),
    ("External GPU on the Pi 5 (NVK WSI, TTM, selector)", "main", "components/pi5/egpu", "pi5/egpu"),
    ("Pi 5 display memory", "main", "components/pi5/display-memory", "pi5/display-memory"),
    ("Gamescope patches", "main", "components/performance/graphics/gamescope", "gamescope"),
    ("Pi 5 Mesa base series (shared by the lanes)", "claude/pi5-vk14", "components/mesa/pi5/base", "mesa/pi5/base"),
    ("Pi 5 combined series", "claude/pi5-vk14", "components/mesa/pi5/combined", "mesa/pi5/combined"),
    ("Pi 5 Vulkan 1.4 (V3DV)", "claude/pi5-vk14", "components/mesa/pi5/vk14", "mesa/pi5/vk14"),
    ("Pi 5 performance", "claude/pi5-perf", "components/mesa/pi5/perf", "mesa/pi5/perf"),
    ("Pi 5 standards (texture formats, KWin and swapchain patches)", "claude/pi5-standards", "components/mesa/pi5/standards", "mesa/pi5/standards"),
    ("Pi 5 OpenGL 4.6 on V3D", "claude/pi5-gl46", "components/mesa/pi5/gl46", "mesa/pi5/gl46"),
    ("Pi 5 Vulkan video", "claude/pi5-vkvideo", "components/mesa/pi5/vkvideo", "mesa/pi5/vkvideo"),
    ("Pi 5 OpenCL (rusticl)", "claude/pi5-opencl", "components/mesa/pi5/opencl", "mesa/pi5/opencl"),
    ("Pi 5 hardware lane", "claude/pi5-hw", "components/mesa/pi5/hw", "mesa/pi5/hw"),
    ("Pi 5 Khronos (OpenVX)", "claude/pi5-khronos", "components/mesa/pi5/khronos", "mesa/pi5/khronos"),
    ("Intel Haswell OpenGL (crocus, rusticl)", "claude/intel-gl", "components/intel/mesa/gl", "mesa/intel/gl"),
    ("Intel Haswell Vulkan (HasVK)", "claude/intel-vk", "components/intel/mesa/vulkan", "mesa/intel/vulkan"),
    ("Intel Haswell performance", "claude/intel-perf", "components/intel/mesa/perf", "mesa/intel/perf"),
    ("Intel shared patches", "claude/intel-vk", "components/intel/mesa/shared", "mesa/intel/shared"),
]

# never published: logs and pictures of runs, old versions, notes, keys, Valve's runtime
LEAVE = re.compile(r"(^|/)(receipts|results[^/]*|pending|ssh|captures?|screens?|shots?)(/|$)|(^|/)(STATUS|CODEX_|CLAUDE_)[^/]*$"
                   r"|\.(png|jpe?g|webp|log|bin|zst|xz|gz|tar|zip|dylib|so|exe|dll|bundle|pem|key|p12|cer|mobileprovision)$"
                   r"|(^|/)(probe-kit[^/]*|physical-progress\.json|source-check\.log|host-packages\.tsv|.*\.nmconnection|ssh\.service)$", re.I)
PRIVATE = [(re.compile(r"/Users/adam/"), "~/"), (re.compile(r"/home/adam[a-z]*/"), "~/"), (re.compile(r"C:\\\\?Users\\\\?adamd\\\\?"), "%USERPROFILE%\\\\"),
           (re.compile(r"\b100\.\d{1,3}\.\d{1,3}\.\d{1,3}\b"), "<host>"), (re.compile(r"\badam[a-z]*@"), "user@")]
NO = re.compile(r"BEGIN [A-Z ]*PRIVATE KEY|gh[pousr]_[A-Za-z0-9]{20,}|sk-ant-|AKIA[0-9A-Z]{16}")


def git(repo, *args, raw=False):
    out = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, check=True)
    return out.stdout if raw else out.stdout.decode().strip()


def copy_tree(repo, ref, folder, to, kept, left):
    data = git(repo, "archive", "--format=tar", ref, *([folder] if folder else []), raw=True)
    with tarfile.open(fileobj=io.BytesIO(data)) as tar:
        for one in tar.getmembers():
            if not one.isfile():
                continue
            inside = one.name[len(folder):].lstrip("/") if folder else one.name
            if LEAVE.search(inside):
                left.append(f"{folder}/{inside}")
                continue
            body = tar.extractfile(one).read()
            try:
                text = body.decode()
            except UnicodeDecodeError:
                left.append(f"{folder}/{inside} (binary)")
                continue
            for pattern, put in PRIVATE:
                text = pattern.sub(put, text)
            if NO.search(text):
                left.append(f"{folder}/{inside} (looks like a key or token)")
                continue
            path = to / inside
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
            if one.mode & 0o111:
                path.chmod(0o755)
            kept.append(str(path))


def main():
    ask = argparse.ArgumentParser()
    ask.add_argument("out")
    ask.add_argument("--os", default=str(Path.home() / "Developer/Command-OS"))
    ask.add_argument("--haswell", default=str(Path.home() / "Developer/haswell-graphics"))
    a = ask.parse_args()
    out, repo = Path(a.out), Path(a.os)
    out.mkdir(parents=True, exist_ok=True)
    manifest = {"schema": "command.drivers.v1", "from": "Command OS", "parts": [], "left_out": []}
    for what, ref, folder, place in PARTS:
        commit = git(repo, "rev-parse", ref)
        kept, left = [], []
        copy_tree(repo, ref, folder, out / place, kept, left)
        manifest["parts"].append({"what": what, "branch": ref, "commit": commit, "from": folder, "to": place, "files": len(kept)})
        manifest["left_out"] += left
        print(f"{place}: {len(kept)} files from {ref} {commit[:9]}")
    haswell = Path(a.haswell)
    if (haswell / ".git").exists():
        kept, left = [], []
        copy_tree(haswell, "HEAD", "", out / "haswell-graphics", kept, left)
        manifest["parts"].append({"what": "haswell-graphics: C++17 SPIR-V compatibility for Haswell GPUs (our own, BSD-2)",
                                  "repo": "haswell-graphics", "commit": git(haswell, "rev-parse", "HEAD"), "to": "haswell-graphics", "files": len(kept)})
        manifest["left_out"] += [f"haswell-graphics/{x}" for x in left]
        print(f"haswell-graphics: {len(kept)} files")
    (out / "MANIFEST.json").write_text(json.dumps(manifest, indent=1) + "\n")
    print(f"left out: {len(manifest['left_out'])} files (MANIFEST.json lists them)")


if __name__ == "__main__":
    sys.exit(main())
